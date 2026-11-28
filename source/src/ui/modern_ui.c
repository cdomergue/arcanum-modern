#include "game/map.h"
#include "game/modern_companions.h"
#include "game/area.h"
#include "ui/modern_map_generator.h"
/* Arcanum Renaissance: native-resolution presentation, independent of world pixels.
 * Original artwork is read from the user's DAT files; gameplay remains upstream.
 */
#include "ui/modern_ui.h"
#include "ui/modern_graphics.h"
#include "ui/modern_gamepad.h"
#include "game/modern_save_directory.h"
#include "ui/modern_version.h"

#include <math.h>
#include <limits.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#define STB_TRUETYPE_IMPLEMENTATION
#include "../../third_party/stb/stb_truetype.h"
#include "modern_portrait_image.inc"

#include "game/anim.h"
#include "game/background.h"
#include "game/critter.h"
#include "game/combat.h"
#include "game/location.h"
#include "game/roof.h"
#include "game/tile_block.h"
#include "game/gsound.h"
#include "game/scroll.h"
#include "game/snd.h"
#include "ui/iso.h"
#include "game/dialog.h"
#include "game/description.h"
#include "game/hrp.h"
#include "ui/charedit_ui.h"
#include "ui/inven_ui.h"
#include "ui/follower_ui.h"
#include "ui/dialog_ui.h"
#include "ui/wmap_ui.h"
#include "ui/tb_ui.h"
#include "ui/spell_ui.h"
#include "ui/skill_ui.h"
#include "game/gamelib.h"
#include "game/modern_autosave.h"
#include "game/object.h"
#include "game/obj_pool.h"
#include "game/item.h"
#include "game/mt_item.h"
#include "game/stat.h"
#include "game/effect.h"
#include "game/modern_background_effects.h"
#include "game/modern_background_rules.h"
#include "game/level.h"
#include "game/modern_compat.h"
#include "game/resistance.h"
#include "game/player.h"
#include "game/quest.h"
#include "game/portrait.h"
#include "game/proto.h"
#include "game/skill.h"
#include "game/spell.h"
#include "game/tech.h"
#include "game/timeevent.h"
#include "game/townmap.h"
#include "ui/hotkey_ui.h"
#include "ui/intgame.h"
#include "ui/item_ui.h"
#include "ui/logbook_ui.h"
#include "ui/mainmenu_ui.h"
#include "ui/slide_ui.h"
#include "ui/written_ui.h"
#include "ui/schematic_ui.h"
#include <tig/tig.h>

#define GLYPH_FIRST 32
#define GLYPH_COUNT 352
#define FONT_COUNT 7
#define BUTTON_FONT 5
#define MENU_BUTTON_FONT 6
#define MAX_BUTTONS 256

typedef struct NativeFont {
    SDL_Texture* texture;
    stbtt_packedchar glyphs[GLYPH_COUNT];
    float density;
    float size;
} NativeFont;

typedef struct ArtTexture {
    tig_art_id_t id;
    SDL_Texture* texture;
    int width, height;
} ArtTexture;

typedef struct Button {
    SDL_FRect rect;
    int action;
    bool enabled;
} Button;

typedef struct BookLine {
    char text[512];
    int style;
    bool heading,entry_start;
    int entry;
} BookLine;

static const SDL_Color GOLD = {210, 178, 105, 255};
static const SDL_Color INK = {47, 35, 25, 255};
static const SDL_Color MUTED = {163, 145, 111, 255};
static const SDL_Color UI_RED = {240, 55, 40, 255};
static const SDL_Color UI_RED_BORDER = {180, 40, 29, 255};
static const SDL_Color UI_RED_WASH = {104, 24, 18, 170};

static const int chapter_art[] = {265, 267, 271, 266, 270, 268, 269};
static SDL_Renderer* renderer;
static SDL_Window* window;
static NativeFont fonts[FONT_COUNT];
static unsigned char* book_font_data;
static size_t book_font_size;
static ArtTexture arts[512];
static int art_count;
static SDL_Texture *wood_texture, *paper_texture;
static SDL_Texture* menu_background;
static SDL_Texture* main_menu_texture;
static float main_menu_width, main_menu_height;
static SDL_Texture* single_player_texture;
static float single_player_width, single_player_height;
static SDL_Texture* hud_atlas;
static float hud_atlas_width,hud_atlas_height;
static bool drawing_hud;
static bool drawing_play_panel;
static SDL_Texture* play_panel_texture;
static SDL_Texture* skill_icons_texture;
static SDL_Texture* control_icons_texture;
static float menu_background_width, menu_background_height;
static Button buttons[MAX_BUTTONS];
static int button_count;
static BookLine* lines;
static size_t line_count, line_capacity;
static bool enabled, in_game, hud, journal, searching, dirty;
static bool click_captured;
static bool menu_suspended;
static int options_tab=-1;
static mes_file_handle_t option_boolean_file=MES_FILE_HANDLE_INVALID;
static int menu_previous_type = -1;
static int menu_hovered_action = -1;
static bool confirming_menu;
static int confirmation_choice;
static char confirmation_text[512];
static int pressed_action = -1, pending_action = -1;
static int chapter, quest_filter, spread, lines_per_page, spread_count;
static int entry_count, matched_count;
static int output_width, output_height;
static float canvas_w = 1600, canvas_h = 900, density = 1;
static float mouse_x, mouse_y, text_width;
static int text_scale = 100;
/* One reading font and one scale for controls, descriptions and the HUD. */
static float text_size(void) { return 20*text_scale/100.0f; }
static float text_line_height(void) { return 27*text_scale/100.0f; }
static bool follow_camera;
static ModernPadState gamepad;
static bool pad_pause_request;
static bool save_directory_open;
static int save_directory_phase;
static void save_directory_tick(void);
static void save_directory_draw(void);
static void save_directory_action(int action);
static void save_directory_cancel(void);
static void save_directory_shutdown(void);
static bool save_directory_event(SDL_Event* event);
static void follow_walk_stop(void);
static void pad_ui_tick(void);
static void pad_draw(void);
static void draw_pad_options(float x,float y,float w);
static bool pad_options_action(int action);
static bool pad_world_ready(void);
static bool pad_combat_preview(ModernCombatPreview* preview);
/* The selected page is transient; deferred actions carry an absolute slot. */
static SDL_Keymod hotbar_mods;
static int hotbar_offset(void) { return (hotbar_mods & SDL_KMOD_SHIFT) ? 10 : 0; }
static void hotbar_event(const SDL_Event* event)
{
    if(event->type==SDL_EVENT_WINDOW_FOCUS_LOST)hotbar_mods=SDL_KMOD_NONE;
    else if(event->type==SDL_EVENT_WINDOW_FOCUS_GAINED)hotbar_mods=SDL_GetModState();
    else if(event->type==SDL_EVENT_KEY_DOWN || event->type==SDL_EVENT_KEY_UP) {
        hotbar_mods=event->key.mod;
        SDL_Keymod bit=event->key.scancode==SDL_SCANCODE_LSHIFT?SDL_KMOD_LSHIFT:
            event->key.scancode==SDL_SCANCODE_RSHIFT?SDL_KMOD_RSHIFT:SDL_KMOD_NONE;
        if(event->type==SDL_EVENT_KEY_DOWN)hotbar_mods|=bit;else hotbar_mods&=~bit;
    }
}

static bool skip_map_generation;
static bool prepare_maps(const char* executable, bool manual);
static void save_settings(void);
static char search[128];
static char message_text[1024];
static Uint64 message_time;
static SDL_FRect panel, book;

static void render_overlay(SDL_Renderer* target);
static int native_panel(void);
static bool panels_event(SDL_Event* event);
static bool panels_action(int action);
static bool tactical_active(void);
static bool maintained_region(float x,float y);
static bool party_region(float x,float y);
static int hit(float x,float y);
static void draw_tactical_spells(void);
static bool selector_item_binding(int action,int64_t* item,int* spell);
static const char* character_text(int number);
static void panels_tick(void);
static void draw_play_panels(void);
static bool play_sheet(void);
static const char* game_text(const char* source);
static const char* tr(const char* fr,const char* en);

static bool handle_event(SDL_Event* event);
static bool handle_ui_event(SDL_Event* event);
static void rebuild_book(void);
static void capture_reviews(void);
static void verify_text_layout(void);
static bool capturing, captured;

const char* modern_ui_translate(const char* fr,const char* en)
{return strcmp(modern_intgame_text(0),"Niveau")==0?fr:en;}

static int codepoint(const char** text)
{
    const unsigned char* p = (const unsigned char*)*text;
    int c = *p++;
    if (c >= 0xC2 && c < 0xE0 && (*p & 0xC0) == 0x80) {
        c = ((c & 31) << 6) | (*p++ & 63);
    } else if (c >= 0xE0 && c < 0xF0 && p[0] && p[1]
        && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80) {
        c = ((c & 15) << 12) | ((p[0] & 63) << 6) | (p[1] & 63);
        p += 2;
    }
    *text = (const char*)p;
    if (c == 0x2018 || c == 0x2019) c = '\'';
    if (c == 0x201C || c == 0x201D) c = '"';
    if (c == 0x2013 || c == 0x2014) c = '-';
    if (c == 0x2026) c = '.';
    if (c < GLYPH_FIRST || c >= GLYPH_FIRST + GLYPH_COUNT) c = '?';
    return c;
}

/* Game strings are Windows-1252; labels and search are UTF-8. */
#include "modern_encoding.h"

static void from_game(const char* src, char* dst, size_t capacity)
{
    size_t n = 0;
    if (!src || !capacity) return;
    while (*src && n + 4 < capacity) {
        unsigned c = (unsigned char)*src++;
        if (c >= 128 && c < 160) c = cp1252[c - 128];
        if (c < 128) dst[n++] = (char)c;
        else if (c < 2048) {
            dst[n++] = (char)(192 | (c >> 6));
            dst[n++] = (char)(128 | (c & 63));
        } else {
            dst[n++] = (char)(224 | (c >> 12));
            dst[n++] = (char)(128 | ((c >> 6) & 63));
            dst[n++] = (char)(128 | (c & 63));
        }
    }
    dst[n] = 0;
}

static SDL_Texture* rgba_texture(int w, int h, Uint32* pixels)
{
    SDL_Texture* t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
        SDL_TEXTUREACCESS_STATIC, w, h);
    if (t) {
        SDL_UpdateTexture(t, NULL, pixels, w * 4);
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
    }
    return t;
}

/* Startup precedes UI initialization: rasterize this localized label without
 * touching the HUD's renderer, fonts or geometry. */
SDL_Texture* modern_ui_loading_label(SDL_Renderer* target,const char* source,float size)
{
    size_t length;
    unsigned char* data=SDL_LoadFile("modern-ui/Book.ttf",&length);
    if(!data)return NULL;
    stbtt_fontinfo font;
    if(!stbtt_InitFont(&font,data,stbtt_GetFontOffsetForIndex(data,0))){SDL_free(data);return NULL;}
    char text[2048];from_game(source,text,sizeof(text));
    float scale=stbtt_ScaleForPixelHeight(&font,size),width=0;
    int ascent,descent,gap;
    stbtt_GetFontVMetrics(&font,&ascent,&descent,&gap);
    const char* p=text;
    while(*p){int advance,bearing;stbtt_GetCodepointHMetrics(&font,codepoint(&p),&advance,&bearing);width+=advance*scale;}
    SDL_Surface* surface=SDL_CreateSurface((int)ceilf(width)+8,(int)ceilf((ascent-descent)*scale)+8,SDL_PIXELFORMAT_RGBA32);
    if(!surface){SDL_free(data);return NULL;}
    SDL_FillSurfaceRect(surface,NULL,0);
    float pen=4;int baseline=(int)ceilf(ascent*scale)+4;
    p=text;
    while(*p) {
        int c=codepoint(&p),w,h,xoff,yoff,advance,bearing;
        unsigned char* bitmap=stbtt_GetCodepointBitmap(&font,scale,scale,c,&w,&h,&xoff,&yoff);
        if(bitmap)for(int y=0;y<h;y++)for(int x=0;x<w;x++) {
            int dx=(int)roundf(pen)+xoff+x,dy=baseline+yoff+y;
            if(dx<0 || dx>=surface->w || dy<0 || dy>=surface->h)continue;
            unsigned char* pixel=(unsigned char*)surface->pixels+dy*surface->pitch+dx*4;
            unsigned a=bitmap[y*w+x];
            pixel[0]=pixel[1]=pixel[2]=255;pixel[3]=(unsigned char)(a+pixel[3]*(255-a)/255);
        }
        stbtt_FreeBitmap(bitmap,NULL);
        stbtt_GetCodepointHMetrics(&font,c,&advance,&bearing);pen+=advance*scale;
    }
    SDL_Texture* texture=SDL_CreateTextureFromSurface(target,surface);
    SDL_DestroySurface(surface);SDL_free(data);
    return texture;
}

static bool make_font(NativeFont* font, unsigned char* data, float size)
{
    const int side = 2048;
    unsigned char* bitmap = calloc(side * side, 1);
    Uint32* pixels = malloc(side * side * sizeof(*pixels));
    if (!bitmap || !pixels) { free(bitmap); free(pixels); return false; }
    stbtt_pack_context pack;
    stbtt_PackBegin(&pack, bitmap, side, side, 0, 1, NULL);
    bool ok = stbtt_PackFontRange(&pack, data, 0, size * density,
        GLYPH_FIRST, GLYPH_COUNT, font->glyphs);
    stbtt_PackEnd(&pack);
    if (ok) {
        for (int i = 0; i < side * side; i++) pixels[i] = ((Uint32)bitmap[i] << 24) | 0xFFFFFF;
        SDL_DestroyTexture(font->texture);
        font->texture = rgba_texture(side, side, pixels);
        font->density = density;
        font->size = size;
        ok = font->texture != NULL;
    }
    free(bitmap); free(pixels);
    return ok;
}

static float text_measure(int font_id, const char* text)
{
    NativeFont* font = &fonts[font_id];
    float width = 0;
    while (*text) {
        int c = codepoint(&text);
        width += font->glyphs[c - GLYPH_FIRST].xadvance / font->density;
    }
    return width;
}

static void text_draw(int font_id, const char* text, float x, float y, SDL_Color color)
{
    NativeFont* font = &fonts[font_id];
    if (!font->texture) return;
    SDL_SetTextureColorMod(font->texture, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(font->texture, color.a);
    float pen = x;
    while (*text) {
        int c = codepoint(&text);
        stbtt_packedchar* g = &font->glyphs[c - GLYPH_FIRST];
        SDL_FRect src = {g->x0, g->y0, g->x1 - g->x0, g->y1 - g->y0};
        SDL_FRect dst = {pen + g->xoff / font->density,
            y + font->size + g->yoff / font->density,
            (g->xoff2 - g->xoff) / font->density,
            (g->yoff2 - g->yoff) / font->density};
        SDL_RenderTexture(renderer, font->texture, &src, &dst);
        pen += g->xadvance / font->density;
    }
}

/* Callers supply the usable width, including any padding they already removed. */
static void text_compact(const char* text,float x,float y,float width,bool center,SDL_Color color)
{
    if(width<=0)return;
    char label[1024];
    /* Reserve room for the suffix and never split a UTF-8 character. */
    const char* end=text;
    while(*end) {
        const char* next=end;codepoint(&next);
        if(next-text>=(int)sizeof(label)-3)break;
        end=next;
    }
    memcpy(label,text,end-text);label[end-text]=0;
    /* Padding arithmetic can round an exact fit down by a fraction of a pixel. */
    if(*end || text_measure(0,label)>width+0.01f) {
        float suffix_width=text_measure(0,"...");
        while(*label && text_measure(0,label)+suffix_width>width) {
            size_t n=strlen(label);do {n--;}while(n>0 && ((unsigned char)label[n]&0xc0)==0x80);
            label[n]=0;
        }
        /* Three supported glyphs: the font atlas maps U+2026 to one dot. */
        if(suffix_width<=width)SDL_strlcat(label,"...",sizeof(label));
        else label[0]=0;
    }
    text_draw(0,label,x+(center?(width-text_measure(0,label))/2:0),y,color);
}

static void centered(int font_id, const char* text, float center, float y, SDL_Color color)
{
    text_draw(font_id, text, center - text_measure(font_id, text) / 2, y, color);
}

static void fill(SDL_FRect r, SDL_Color c)
{
    SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a);
    SDL_RenderFillRect(renderer, &r);
}

static void outline(SDL_FRect r, SDL_Color c)
{
    SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a);
    SDL_RenderRect(renderer, &r);
}

static void rule(float x, float y, float w, SDL_Color c)
{
    SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a);
    SDL_RenderLine(renderer, x, y, x + w, y);
}

static bool inside(SDL_FRect r, float x, float y)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

#include "modern_button_text.inc"

static void material(SDL_Texture* texture, SDL_FRect rect)
{
    SDL_RenderTexture(renderer, texture, NULL, &rect);
}

static bool native_menu(void);
static void main_menu_label(SDL_FRect rect,const char* label,SDL_Color color,bool pressed,bool title);

static bool ornate_menu_style(void)
{
    if(!single_player_texture || !main_menu_texture || !fonts[4].texture || !native_menu())return false;
    switch(mainmenu_ui_window_type_get()) {
    case MM_WINDOW_SINGLE_PLAYER:case MM_WINDOW_PICK_NEW_OR_PREGEN:
    case MM_WINDOW_MAINMENU_IN_PLAY:case MM_WINDOW_MAINMENU_IN_PLAY_LOCKED:
    case MM_WINDOW_26:case MM_WINDOW_OPTIONS:
    case MM_WINDOW_LOAD_GAME:case MM_WINDOW_SAVE_GAME:
    case MM_WINDOW_NEW_CHAR:case MM_WINDOW_PREGEN_CHAR:case MM_WINDOW_CHAREDIT:return true;
    default:return false;
    }
}

static void texture_frame(SDL_Texture* texture,SDL_FRect src,SDL_FRect dst,float sx,float sy,float edge)
{
    float dx=fminf(edge,dst.w/2),dy=fminf(edge,dst.h/2);
    float xs[]={src.x,src.x+sx,src.x+src.w-sx,src.x+src.w};
    float ys[]={src.y,src.y+sy,src.y+src.h-sy,src.y+src.h};
    float xd[]={dst.x,dst.x+dx,dst.x+dst.w-dx,dst.x+dst.w};
    float yd[]={dst.y,dst.y+dy,dst.y+dst.h-dy,dst.y+dst.h};
    for(int y=0;y<3;y++)for(int x=0;x<3;x++) {
        SDL_FRect s={xs[x],ys[y],xs[x+1]-xs[x],ys[y+1]-ys[y]};
        SDL_FRect d={xd[x],yd[y],xd[x+1]-xd[x],yd[y+1]-yd[y]};
        SDL_RenderTexture(renderer,texture,&s,&d);
    }
}

static void menu_plaque(SDL_FRect rect,bool available,bool pressed)
{
    float sx=main_menu_width/1672,sy=main_menu_height/941;
    SDL_FRect src={662*sx,432*sy,348*sx,83*sy};
    Uint8 shade=!available?115:pressed?185:255;
    SDL_SetTextureColorMod(main_menu_texture,shade,shade,shade);
    texture_frame(main_menu_texture,src,rect,24*sx,20*sy,fminf(16,rect.h*.24f));
    SDL_SetTextureColorMod(main_menu_texture,255,255,255);
}

static void hud_panel(SDL_FRect rect)
{
    if(play_panel_texture) {
        float width,height;SDL_GetTextureSize(play_panel_texture,&width,&height);
        float edge=fminf(10,rect.h*.2f);
        texture_frame(play_panel_texture,(SDL_FRect){0,0,width,height},rect,120*width/1536,120*height/1024,edge);
        fill((SDL_FRect){rect.x+edge,rect.y+edge,rect.w-2*edge,rect.h-2*edge},(SDL_Color){8,5,3,100});
    } else {
        material(wood_texture,rect);outline(rect,MUTED);
    }
}

/* Size short HUD hints from the visible glyphs, not a fixed-height plaque. */
static void hud_control_hint(const char* label,SDL_FRect anchor,float center_x,float max_width)
{
    float width=fminf(fminf(max_width,canvas_w-16),ceilf(button_text_bounds(0,label).w)+24);
    ButtonTextLayout layout=button_text_layout(0,label,width-24,2*text_line_height());
    float height=ceilf(layout.height)+20;
    float y=anchor.y>canvas_h/2?anchor.y-height-6:anchor.y+anchor.h+6;
    SDL_FRect tip={fmaxf(8,fminf(canvas_w-width-8,center_x-width/2)),
        fmaxf(8,fminf(canvas_h-height-8,y)),width,height};
    hud_panel(tip);
    button_label(0,label,(SDL_FRect){tip.x+12,tip.y+10,tip.w-24,tip.h-20},true,GOLD);
}

static SDL_Color menu_control_color(SDL_FRect rect,bool selected,bool available)
{
    if(!available)return MUTED;
    if(selected || inside(rect,mouse_x,mouse_y))return UI_RED;
    if(drawing_play_panel || drawing_hud || ornate_menu_style())return (SDL_Color){236,216,177,255};
    return GOLD;
}

static void frame(SDL_FRect rect)
{
    if(drawing_play_panel && play_panel_texture) {
        float width,height;SDL_GetTextureSize(play_panel_texture,&width,&height);
        texture_frame(play_panel_texture,(SDL_FRect){0,0,width,height},rect,120*width/1536,120*height/1024,24);
        return;
    }
    if(ornate_menu_style()) {
        float sx=single_player_width/1672,sy=single_player_height/941;
        texture_frame(single_player_texture,(SDL_FRect){522*sx,14*sy,633*sx,790*sy},rect,132*sx,150*sy,24);
        SDL_BlendMode blend;SDL_GetRenderDrawBlendMode(renderer,&blend);
        SDL_SetRenderDrawBlendMode(renderer,SDL_BLENDMODE_BLEND);
        fill((SDL_FRect){rect.x+24,rect.y+24,rect.w-48,rect.h-48},(SDL_Color){8,5,3,165});
        SDL_SetRenderDrawBlendMode(renderer,blend);
        return;
    }
    fill((SDL_FRect){rect.x + 6, rect.y + 9, rect.w, rect.h}, (SDL_Color){0,0,0,135});
    material(wood_texture, rect);
    outline(rect, (SDL_Color){14,9,6,255});
    outline((SDL_FRect){rect.x+2,rect.y+2,rect.w-4,rect.h-4}, (SDL_Color){126,94,48,255});
    outline((SDL_FRect){rect.x+5,rect.y+5,rect.w-10,rect.h-10}, (SDL_Color){48,30,19,255});
    for (int i=0;i<4;i++) {
        float x=rect.x+(i%2 ? rect.w-12 : 12), y=rect.y+(i/2 ? rect.h-12 : 12);
        fill((SDL_FRect){x-2,y-2,5,5}, (SDL_Color){32,20,10,255});
        fill((SDL_FRect){x-1,y-2,3,3}, GOLD);
    }
}

static void hud_sprite(SDL_FRect src,SDL_FRect dst,float corner_x,float corner_y)
{
    float sx=hud_atlas_width/1536,sy=hud_atlas_height/1024;
    src.x*=sx;src.w*=sx;src.y*=sy;src.h*=sy;
    SDL_FRect middle_src={src.x,src.y+src.h*corner_y,src.w,src.h*(1-2*corner_y)};
    SDL_FRect middle_dst={dst.x,dst.y+dst.h*corner_y,dst.w,dst.h*(1-2*corner_y)};
    SDL_RenderTexture(renderer,hud_atlas,&middle_src,&middle_dst);
    int rows=(int)ceilf(dst.h*corner_y);
    if(rows<1)rows=1;
    for(int i=0;i<rows;i++)for(int bottom=0;bottom<2;bottom++) {
        float inset=corner_x*(1-(i+.5f)/rows);
        float y=bottom?1-corner_y*(i+1)/rows:corner_y*i/rows;
        float height=fminf(1-y,corner_y/rows+1/dst.h);
        SDL_FRect s={src.x+src.w*inset,src.y+src.h*y,src.w*(1-2*inset),src.h*height};
        SDL_FRect d={dst.x+dst.w*inset,dst.y+dst.h*y,dst.w*(1-2*inset),dst.h*height};
        SDL_RenderTexture(renderer,hud_atlas,&s,&d);
    }
}

static void hud_frame(SDL_FRect rect,bool footer)
{
    if(!hud_atlas){frame(rect);return;}
    hud_sprite(footer?(SDL_FRect){15,366,1508,282}:(SDL_FRect){14,148,1510,126},rect,
        footer?40/1508.f:44/1510.f,footer?40/282.f:44/126.f);
}

static void hud_button_surface(SDL_FRect rect,bool selected,bool available,bool pressed)
{
    SDL_FRect src=rect.w>rect.h*1.8f?(SDL_FRect){385,790,465,138}:(SDL_FRect){924,751,195,193};
    float sx=hud_atlas_width/1536,sy=hud_atlas_height/1024;
    src.x*=sx;src.w*=sx;src.y*=sy;src.h*=sy;
    Uint8 shade=!available?110:pressed?165:255;
    SDL_SetTextureColorMod(hud_atlas,shade,shade,shade);
    texture_frame(hud_atlas,src,rect,22*sx,22*sy,6);
    SDL_SetTextureColorMod(hud_atlas,255,255,255);
    if(selected || (available && inside(rect,mouse_x,mouse_y)))
        outline((SDL_FRect){rect.x+3,rect.y+3,rect.w-6,rect.h-6},UI_RED_BORDER);
}

static ArtTexture* art_get(tig_art_id_t id)
{
    for (int i=0;i<art_count;i++) if (arts[i].id==id) return &arts[i];
    if (art_count >= (int)SDL_arraysize(arts)) return NULL;
    TigArtFrameData fd;
    if (tig_art_frame_data(id,&fd)!=TIG_OK || fd.width<=0 || fd.height<=0) return NULL;
    TigVideoBufferCreateInfo ci = {0};
    ci.width=fd.width; ci.height=fd.height;
    ci.background_color=tig_color_make(255,0,255);
    TigVideoBuffer* vb;
    if (tig_video_buffer_create(&ci,&vb)!=TIG_OK) return NULL;
    TigRect rect={0,0,fd.width,fd.height};
    TigArtBlitInfo bi={0};
    bi.art_id=id; bi.src_rect=&rect; bi.dst_rect=&rect; bi.dst_video_buffer=vb;
    if (tig_art_blit(&bi)!=TIG_OK) {tig_video_buffer_destroy(vb);return NULL;}
    TigVideoBufferData bd;
    tig_video_buffer_lock(vb);
    tig_video_buffer_data(vb,&bd);
    Uint32* pixels=malloc(fd.width*fd.height*4);
    if (!pixels) {tig_video_buffer_unlock(vb);tig_video_buffer_destroy(vb);return NULL;}
    for(int y=0;y<fd.height;y++) for(int x=0;x<fd.width;x++) {
        Uint32 p=((Uint32*)((unsigned char*)bd.pixels+y*bd.pitch))[x];
        pixels[y*fd.width+x]=(p&0xFFFFFF)==(ci.background_color&0xFFFFFF) ? 0 : (p|0xFF000000);
    }
    ArtTexture* art=&arts[art_count++];
    art->id=id;art->width=fd.width;art->height=fd.height;
    art->texture=rgba_texture(fd.width,fd.height,pixels);
    free(pixels);tig_video_buffer_unlock(vb);tig_video_buffer_destroy(vb);
    return art;
}

static void draw_art_id(tig_art_id_t id, SDL_FRect rect, bool fit)
{
    if(skill_icons_texture && tig_art_type(id)==TIG_ART_TYPE_INTERFACE) {
        const int icons[]={279,280,282,278};
        /* Sample the supplied atlas directly: retain its alpha and silver frames. */
        const SDL_FRect cells[]={{62,63,539,523},{655,63,539,523},{62,656,539,526},{655,656,539,526}};
        for(int i=0;i<4;i++)if(tig_art_num_get(id)==icons[i]) {
            SDL_FRect src=cells[i];
            if(fit){float scale=fminf(rect.w/src.w,rect.h/src.h);rect.x+=(rect.w-src.w*scale)/2;rect.y+=(rect.h-src.h*scale)/2;rect.w=src.w*scale;rect.h=src.h*scale;}
            SDL_RenderTexture(renderer,skill_icons_texture,&src,&rect);return;
        }
    }
    ArtTexture* art=art_get(id);
    if (!art || !art->texture) return;
    if (fit) {
        float s=fminf(rect.w/art->width,rect.h/art->height);
        rect.x+=(rect.w-art->width*s)/2;rect.y+=(rect.h-art->height*s)/2;
        rect.w=art->width*s;rect.h=art->height*s;
    }
    SDL_RenderTexture(renderer,art->texture,NULL,&rect);
}

static void draw_art(int number, SDL_FRect rect, bool fit)
{
    tig_art_id_t id;
    if(tig_art_interface_id_create(number,0,0,0,&id)==TIG_OK) draw_art_id(id,rect,fit);
}

/* Generated brass atlas: source bounds exclude transparent cell padding. */
static bool control_symbol(SDL_FRect rect,const char* label,bool available,bool highlighted)
{
    /* Party grouping marks are icons: they must fit the 22 px control even
     * when the reading font is enlarged, and must not create overflow hints. */
    if(label && (!strcmp(label,"=") || !strcmp(label,"/"))) {
        SDL_Color color=available?(highlighted?UI_RED:GOLD):MUTED;
        /* Use the interface typeface, with a fixed optical size and enough
         * clearance from the brass bevel. Center the visible glyph itself. */
        NativeFont* font=&fonts[BUTTON_FONT];
        if(!font->texture)return true;
        stbtt_packedchar* g=&font->glyphs[(unsigned char)*label-GLYPH_FIRST];
        float scale=16/(font->size*font->density);
        float w=(g->xoff2-g->xoff)*scale,h=(g->yoff2-g->yoff)*scale;
        float fit=fminf(1,fminf(rect.w*.45f/w,rect.h*.45f/h));
        w*=fit;h*=fit;
        SDL_FRect src={g->x0,g->y0,g->x1-g->x0,g->y1-g->y0};
        SDL_FRect dst={rect.x+(rect.w-w)/2,rect.y+(rect.h-h)/2,w,h};
        SDL_SetTextureColorMod(font->texture,color.r,color.g,color.b);
        SDL_SetTextureAlphaMod(font->texture,color.a);
        SDL_RenderTexture(renderer,font->texture,&src,&dst);
        return true;
    }
    static const char* labels[]={"<","^","v",">","+","-","<<",">>"};
    static const SDL_FRect cells[]={
        {93,98,236,310},{527,105,305,268},{948,141,320,245},{1447,97,233,311},
        {88,507,294,292},{512,599,315,112},{924,524,324,260},{1411,524,303,256}
    };
    if(!control_icons_texture || !label)return false;
    int index=-1;
    for(int i=0;i<8;i++)if(strcmp(label,labels[i])==0){index=i;break;}
    if(index<0)return false;
    SDL_FRect src=cells[index];
    float side=fminf(28,fminf(rect.w,rect.h)*.62f);
    float scale=side/fmaxf(src.w,src.h);
    SDL_FRect dst={rect.x+(rect.w-src.w*scale)/2,rect.y+(rect.h-src.h*scale)/2,src.w*scale,src.h*scale};
    Uint8 brightness=available?(highlighted?255:215):145;
    SDL_Color tint=available && highlighted?UI_RED:(SDL_Color){brightness,brightness,brightness,255};
    SDL_SetTextureColorMod(control_icons_texture,tint.r,tint.g,tint.b);
    SDL_SetTextureAlphaMod(control_icons_texture,available?255:140);
    SDL_RenderTexture(renderer,control_icons_texture,&src,&dst);
    return true;
}

static void button(SDL_FRect rect, int action, const char* label, int icon, bool active, bool available)
{
    bool hover=available && inside(rect,mouse_x,mouse_y);
    if((drawing_hud || drawing_play_panel) && hud_atlas) {
        hud_button_surface(rect,active,available,hover && pressed_action==action);
    } else if(ornate_menu_style()) {
        menu_plaque(rect,available,hover && pressed_action==action);
        if(active || hover)outline((SDL_FRect){rect.x+3,rect.y+3,rect.w-6,rect.h-6},UI_RED_BORDER);
    } else {
        fill(rect,(SDL_Color){35,25,18,245});
        if(active || hover)fill(rect,UI_RED_WASH);
        outline(rect,active||hover?UI_RED_BORDER:(SDL_Color){112,83,45,255});
        rule(rect.x+1,rect.y+1,rect.w-2,(SDL_Color){145,111,62,100});
    }
    if(icon>=0) draw_art(icon,(SDL_FRect){rect.x+9,rect.y+6,rect.h-12,rect.h-12},true);
    if(label && *label && !(icon<0 && control_symbol(rect,label,available,active||hover))) {
        SDL_Color color=menu_control_color(rect,active,available);
        SDL_FRect text_rect=icon>=0
            ? (SDL_FRect){rect.x+rect.h+3,rect.y+3,rect.w-rect.h-9,rect.h-6}
            : (SDL_FRect){rect.x+8,rect.y+3,rect.w-16,rect.h-6};
        button_label(BUTTON_FONT,label,text_rect,icon<0,color);
    }
    if(!available && !ornate_menu_style() && !((drawing_hud || drawing_play_panel) && hud_atlas)) fill(rect,(SDL_Color){0,0,0,85});
    if(button_count<MAX_BUTTONS) buttons[button_count++]=(Button){rect,action,available};
}

#include "modern_notebook.inc"
#include "modern_background_profile.inc"

static void add_line(const char* text,int style,bool heading)
{
    if(line_count==line_capacity) {
        size_t capacity=line_capacity?line_capacity*2:256;
        BookLine* grown=realloc(lines,capacity*sizeof(*lines));
        if(!grown) return;
        lines=grown;line_capacity=capacity;
    }
    SDL_strlcpy(lines[line_count].text,text,sizeof(lines[line_count].text));
    lines[line_count].style=style;lines[line_count].heading=heading;
    lines[line_count].entry=current_entry;lines[line_count].entry_start=false;line_count++;
}

static void wrap_text(const char* input,int style)
{
    const char *p=input;
    bool first=true;
    while(*p) {
        while(*p==' ' || *p=='\r' || *p=='\t') p++;
        if(*p=='\n') {p++;first=false;continue;}
        if(!*p) break;
        const char *start=p,*scan=p,*last_space=NULL,*end=p;
        float width=0;
        int f=(first && chapter<4)?0:1;
        while(*scan && *scan!='\n' && *scan!='\r') {
            const char* prev=scan;
            int c=codepoint(&scan);
            float advance=fonts[f].glyphs[c-GLYPH_FIRST].xadvance/fonts[f].density;
            if(width+advance>text_width || scan-start>=500) {
                end=last_space?last_space:prev;
                if(end==start) end=scan;
                break;
            }
            if(*prev==' ' || *prev=='\t') last_space=prev;
            width+=advance;end=scan;
        }
        if(end==start) {p++;continue;}
        char row[512];size_t length=(size_t)(end-start);
        memcpy(row,start,length);row[length]=0;
        add_line(row,style,f==0);
        p=end;
        while(*p==' ' || *p=='\t') p++;
        if(*p=='\n' || *p=='\r') {p++;first=false;}
    }
    add_line("",style,false);
}

static void fold(const char* src,char* dst,size_t size)
{
    size_t n=0;
    while(*src && n+1<size) {
        int c=codepoint(&src);
        if(c>='A' && c<='Z') c+=32;
        if(c>=0xC0 && c<=0xDF) c+=32;
        if(c>=0xE0 && c<=0xE5) c='a';
        if(c>=0xE8 && c<=0xEB) c='e';
        if(c>=0xEC && c<=0xEF) c='i';
        if(c>=0xF2 && c<=0xF6) c='o';
        if(c>=0xF9 && c<=0xFC) c='u';
        if(c==0xE7) c='c';
        dst[n++]=c<128?(char)c:'?';
    }
    dst[n]=0;
}

static bool quest_filter_matches(int filter,int state)
{
    switch(filter) {
    case 1:return state==QUEST_STATE_ACCEPTED || state==QUEST_STATE_ACHIEVED;
    case 2:return state==QUEST_STATE_COMPLETED;
    case 3:return state==QUEST_STATE_BOTCHED || state==QUEST_STATE_OTHER_COMPLETED;
    case 4:return state==QUEST_STATE_MENTIONED;
    default:return state!=QUEST_STATE_UNKNOWN;
    }
}

#include "modern_companion_journal.inc"

static void rebuild_book(void)
{
    char raw[32768],utf8[65536],haystack[65536],needle[256];
    notebook_sync();
    line_count=0;matched_count=0;
    if(chapter==7)modern_companions_refresh();
    entry_count=chapter==7?modern_companions_count():modern_logbook_select(chapter);
    char profile_title[96],profile_story[1024];
    bool personal_background=chapter==5 && background_profile_read(player_get_local_pc_obj(),profile_title,sizeof(profile_title),profile_story,sizeof(profile_story));
    if(personal_background && entry_count==0)entry_count=1;
    fold(search,needle,sizeof(needle));
    for(int i=0;i<entry_count;i++) {
        int style=chapter==7?0:modern_logbook_entry(i,raw,sizeof(raw));
        current_entry=chapter==7?-1:modern_logbook_id(i);
        if(chapter!=7 && journal_favorites && journal_mark_index(chapter,current_entry)<0)continue;
        if(chapter==1 && !quest_filter_matches(quest_filter,quest_state_get(player_get_local_pc_obj(),current_entry)))continue;
        if(chapter==7)companion_journal_entry(i,utf8,sizeof(utf8));
        else from_game(raw,utf8,sizeof(utf8));
        if(personal_background)snprintf(utf8,sizeof(utf8),"%s\n%s",profile_title,profile_story);
        fold(utf8,haystack,sizeof(haystack));
        if(*needle && !strstr(haystack,needle)) continue;
        if(!*utf8) continue;
        matched_count++;
        size_t first=line_count;wrap_text(utf8,style);
        if(line_count>first){lines[first].entry_start=true;if(chapter==7)lines[first].heading=true;}
    }
    current_entry=-1;
    if(line_count==0) add_line(*search?tr("Aucune entrée ne correspond à la recherche.","No entries match your search."):tr("Aucune entrée dans cette rubrique.","No entries in this section."),0,false);
    /* Keep a date heading with its following line, including on narrow screens. */
    BookLine* unpaged=lines;
    size_t unpaged_count=line_count;
    lines=NULL;line_count=0;line_capacity=0;
    for(size_t i=0;i<unpaged_count;i++) {
        if(chapter==7 && unpaged[i].entry_start) {
            size_t end=i+1;
            while(end<unpaged_count && !unpaged[end].entry_start)end++;
            while(end>i && !unpaged[end-1].text[0])end--;
            size_t length=end-i,remaining=lines_per_page-line_count%lines_per_page;
            if(length<=(size_t)lines_per_page && length>remaining)
                while(line_count%lines_per_page)add_line("",0,false);
        }
        if(unpaged[i].heading && i+1<unpaged_count
            && line_count % lines_per_page == (size_t)(lines_per_page-1)) add_line("",0,false);
        if(!unpaged[i].text[0] && line_count % lines_per_page == 0) continue;
        add_line(unpaged[i].text,unpaged[i].style,unpaged[i].heading);
        lines[line_count-1].entry=unpaged[i].entry;lines[line_count-1].entry_start=unpaged[i].entry_start;
    }
    free(unpaged);
    spread_count=(int)((line_count+2*lines_per_page-1)/(2*lines_per_page));
    if(spread_count<1) spread_count=1;
    if(journal_jump>=0){
        for(size_t i=0;i<line_count;i++)if(lines[i].entry==journal_jump){spread=(int)i/(2*lines_per_page);break;}
        journal_jump=-1;
    }
    if(spread>=spread_count) spread=spread_count-1;
    if(spread<0) spread=0;
    dirty=false;
}

static void update_geometry(void)
{
    int w,h;
    SDL_GetCurrentRenderOutputSize(renderer,&w,&h);
    float next_density=(float)h/900.0f;
    if(next_density<0.5f) next_density=0.5f;
    bool rebuild=w!=output_width || h!=output_height || fonts[1].size!=text_size();
    if(rebuild) {
        output_width=w;output_height=h;density=next_density;
        canvas_w=w/density;canvas_h=h/density;
        make_font(&fonts[0],book_font_data,text_size());
        make_font(&fonts[1],book_font_data,text_size());
        make_font(&fonts[2],book_font_data,24*text_scale/100.0f);
        make_font(&fonts[3],book_font_data,30*text_scale/100.0f);
        dirty=true;
    }
    if(rebuild) {
        make_font(&fonts[BUTTON_FONT],book_font_data,text_size());
        make_font(&fonts[MENU_BUTTON_FONT],book_font_data,text_size());
        make_font(&fonts[4],book_font_data,42*text_scale/100.0f);
    }
    float width=fminf(1270,canvas_w-56);
    panel=(SDL_FRect){(canvas_w-width)/2,90,width,650};
    book=(SDL_FRect){panel.x+219,panel.y+65,panel.w-251,panel.h-118};
    text_width=(book.w-104)/2-70;
    lines_per_page=(int)((book.h-115)/(text_line_height()));
    if(lines_per_page<1) lines_per_page=1;
}

/* Small journal symbols rendered at output resolution, independent of fonts. */
static void journal_symbol(SDL_FRect r,bool pin,bool active,bool available)
{
    SDL_FPoint points[18];int count=pin?16:10;
    float cx=r.x+r.w/2,cy=r.y+r.h/2,scale=fminf(r.w,r.h)*.43f;
    if(pin) {
        for(int i=0;i<15;i++) {
            float a=(150+i*(240.0f/14))*.017453293f;
            points[i]=(SDL_FPoint){cx+cosf(a)*scale*.72f,cy-scale*.32f+sinf(a)*scale*.72f};
        }
        points[15]=(SDL_FPoint){cx,cy+scale};
    } else {
        for(int i=0;i<10;i++) {
            float a=(-90+i*36)*.017453293f,rad=scale*(i%2?.45f:1);
            points[i]=(SDL_FPoint){cx+cosf(a)*rad,cy+sinf(a)*rad};
        }
    }
    SDL_Vertex vertices[19];int indices[54];
    bool highlighted=available && (active || inside(r,mouse_x,mouse_y));
    SDL_FColor face=highlighted?(SDL_FColor){.78f,.12f,.08f,1}:(SDL_FColor){.23f,.17f,.09f,1};
    if(!available)face=(SDL_FColor){.22f,.20f,.16f,.7f};
    vertices[0]=(SDL_Vertex){{cx,cy-scale*.2f},face,{0,0}};
    for(int i=0;i<count;i++) {
        SDL_FColor edge=face;float shade=points[i].y<cy?1.15f:.72f;
        edge.r=fminf(1,edge.r*shade);edge.g=fminf(1,edge.g*shade);edge.b=fminf(1,edge.b*shade);
        vertices[i+1]=(SDL_Vertex){points[i],edge,{0,0}};
        indices[i*3]=0;indices[i*3+1]=i+1;indices[i*3+2]=(i+1)%count+1;
    }
    SDL_RenderGeometry(renderer,NULL,vertices,count+1,indices,count*3);
    points[count]=points[0];SDL_Color border=highlighted?UI_RED:available?GOLD:MUTED;
    SDL_SetRenderDrawColor(renderer,border.r,border.g,border.b,available?255:110);
    SDL_RenderLines(renderer,points,count+1);
    if(pin) {
        SDL_FPoint hole[13];
        for(int i=0;i<=12;i++){float a=i*.523598776f;hole[i]=(SDL_FPoint){cx+cosf(a)*scale*.25f,cy-scale*.32f+sinf(a)*scale*.25f};}
        SDL_SetRenderDrawColor(renderer,37,26,15,255);SDL_RenderLines(renderer,hole,13);
    }
}

static void draw_journal(void)
{
    const char* symbol_hint=NULL;SDL_FRect symbol_hover={0};
    notebook_sync();journal_target_count=0;
    fill((SDL_FRect){0,0,canvas_w,canvas_h},(SDL_Color){8,6,4,160});
    SDL_FRect journal_frame=panel;
    if(chapter==7)journal_frame.h+=58;
    frame(journal_frame);
    text_draw(3,game_text(modern_intgame_text(1004)),panel.x+26,panel.y+17,GOLD);
    button_label(0,tr("CARNET DE VOYAGE","TRAVEL JOURNAL"),(SDL_FRect){panel.x+27,panel.y+56,174,34},false,MUTED);
    for(int i=0;i<8;i++) {
        SDL_FRect r={panel.x+21,panel.y+100+i*51,180,44};
        button(r,100+i,journal_chapter_label(i),i<7?chapter_art[i]:-1,chapter==i,true);
    }
    rule(panel.x+27,panel.y+520,163,(SDL_Color){121,86,44,255});
    button_label(0,tr("Taille du texte","Text size"),(SDL_FRect){panel.x+28,panel.y+529,165,34},false,MUTED);
    button((SDL_FRect){panel.x+28,panel.y+565,64,34},202,"A-",-1,false,text_scale>75);
    button((SDL_FRect){panel.x+103,panel.y+565,64,34},203,"A+",-1,false,text_scale<150);
    button((SDL_FRect){panel.x+panel.w-49,panel.y+16,30,30},200,"X",-1,false,true);
    SDL_FRect sr={book.x+18,panel.y+20,book.w-80,33};
    fill(sr,(SDL_Color){19,14,10,255});outline(sr,searching || inside(sr,mouse_x,mouse_y)?UI_RED_BORDER:(SDL_Color){113,85,47,255});
    button_label(0,*search?search:tr("Rechercher dans cette rubrique...","Search this section..."),(SDL_FRect){sr.x+12,sr.y+2,sr.w-24,sr.h-4},false,*search?GOLD:MUTED);
    if(searching) {
        float caret=fminf(sr.x+sr.w-6,sr.x+12+text_measure(0,search));
        if((SDL_GetTicks()/450)%2==0) fill((SDL_FRect){caret,sr.y+7,1,18},GOLD);
    }
    buttons[button_count++]=(Button){sr,201,true};
    /* The original blank spread supplies its binding and worn parchment edges. */
    draw_art(261,book,false);
    float gutter=book.x+book.w/2;
    SDL_FRect pages[2]={{book.x+30,book.y+22,book.w/2-35,book.h-40},
        {gutter+5,book.y+22,book.w/2-35,book.h-40}};
    for(int i=0;i<2;i++) {
        material(paper_texture,pages[i]);
        for(int j=0;j<25;j++) {
            float gx = i == 0 ? pages[i].x+pages[i].w-25+j : pages[i].x+j;
            fill((SDL_FRect){gx,pages[i].y,1,pages[i].h},
                (SDL_Color){60,39,21,(Uint8)((i==0?j:24-j)*2)});
        }
        for(int j=0;j<6;j++) {
            rule(pages[i].x,pages[i].y+j,pages[i].w,(SDL_Color){87,62,30,(Uint8)(35-j*5)});
            rule(pages[i].x,pages[i].y+pages[i].h-j,pages[i].w,(SDL_Color){87,62,30,(Uint8)(35-j*5)});
        }
    }
    centered(2,journal_chapter_label(chapter),pages[0].x+pages[0].w/2,book.y+31,INK);
    centered(2,journal_chapter_label(chapter),pages[1].x+pages[1].w/2,book.y+31,INK);
    rule(pages[0].x+24,book.y+65,pages[0].w-48,(SDL_Color){137,115,75,150});
    rule(pages[1].x+24,book.y+65,pages[1].w-48,(SDL_Color){137,115,75,150});
    if(dirty) rebuild_book();
    for(int side=0;side<2;side++) {
        int start=(spread*2+side)*lines_per_page;
        for(int row=0;row<lines_per_page && start+row<(int)line_count;row++) {
            BookLine* l=&lines[start+row];
            SDL_Color c=INK;
            if(l->heading) c=(SDL_Color){114,76,37,255};
            else if(l->style==1) c=(SDL_Color){34,63,78,255};
            else if(l->style==2) c=(SDL_Color){49,84,47,255};
            else if(l->style==3) c=(SDL_Color){121,44,36,255};
            float x=pages[side].x+22,y=book.y+80+row*text_line_height();
            text_draw(l->heading?0:1,l->text,x,y,c);
            if(l->entry_start && l->entry>=0 && journal_target_count<64){
                int index=journal_target_count++;journal_targets[index]=(JournalMark){chapter,l->entry};
                float bx=pages[side].x+pages[side].w-63;
                bool favorite=journal_mark_index(chapter,l->entry)>=0,tracked=tracked_quest==l->entry;
                SDL_FRect star={bx,y,27,27},pin={bx+30,y,27,27};
                button(star,2000+index*2,"",-1,favorite,true);journal_symbol(star,false,favorite,true);
                if(inside(star,mouse_x,mouse_y)){symbol_hover=star;symbol_hint=favorite?tr("Retirer des favoris","Remove favorite"):tr("Ajouter aux favoris","Add favorite");}
                if(chapter==1){
                    bool can_track=l->style==1 || tracked;
                    button(pin,2001+index*2,"",-1,tracked,can_track);journal_symbol(pin,true,tracked,can_track);
                    if(inside(pin,mouse_x,mouse_y)){symbol_hover=pin;symbol_hint=tracked?tr("Ne plus suivre cette quête","Stop tracking quest"):can_track?tr("Suivre cette quête","Track quest"):tr("Cette quête n’est pas en cours","This quest is not in progress");}
                }
            }
            if(l->style==4 && !l->heading) rule(x,y+text_size()*.65f,text_measure(1,l->text),c);
        }
        char number[32];snprintf(number,sizeof(number),"- %d -",spread*2+side+1);
        button_label(0,number,(SDL_FRect){pages[side].x,book.y+book.h-43,pages[side].w,27},true,INK);
    }
    const char* previous_label=tr("< Précédent","< Previous");
    const char* next_label=tr("Suivant >","Next >");
    /* Size both controls from the complete translated labels at the chosen
     * reading size, so the arrow cannot wrap onto a line of its own. */
    float nav_width=ceilf(fmaxf(button_text_bounds(BUTTON_FONT,previous_label).w,
        button_text_bounds(BUTTON_FONT,next_label).w))+32;
    nav_width=fmaxf(150,nav_width);
    float nav_y=panel.y+panel.h-48;
    button((SDL_FRect){book.x+20,nav_y,nav_width,40},204,previous_label,-1,false,spread>0);
    button((SDL_FRect){book.x+book.w-20-nav_width,nav_y,nav_width,40},205,next_label,-1,false,spread+1<spread_count);
    char footer[100];snprintf(footer,sizeof(footer),"%d %s   ·   %d / %d",matched_count,matched_count==1?tr("entrée","entry"):tr("entrées","entries"),spread+1,spread_count);
    button_label(0,footer,(SDL_FRect){book.x+30+nav_width,nav_y,book.w-60-2*nav_width,40},true,GOLD);
    float filter_y=panel.y+panel.h+14;
    if(chapter==7) {
        rule(book.x+20,panel.y+panel.h+2,book.w-40,(SDL_Color){121,86,44,180});
        button_label(0,tr("Derniers lieux connus. Certaines séparations anciennes restent inconnues.","Last known locations. Some earlier separations cannot be recovered."),
            (SDL_FRect){book.x+20,panel.y+panel.h+8,book.w-40,40},true,MUTED);
    }
    SDL_FRect favorites={book.x+book.w-155,filter_y,140,30};
    if(chapter!=7) {
    button(favorites,2300,"",-1,journal_favorites,true);
    journal_symbol((SDL_FRect){favorites.x+5,favorites.y+2,26,26},false,journal_favorites,true);
    button_label(0,tr("Favoris","Favorites"),(SDL_FRect){favorites.x+36,favorites.y+2,favorites.w-42,favorites.h-4},false,menu_control_color(favorites,journal_favorites,true));
    }
    if(chapter==1) {
        const char* filters[]={tr("Toutes","All"),tr("En cours","In progress"),game_text(modern_logbook_state_label(QUEST_STATE_COMPLETED)),game_text(modern_logbook_state_label(QUEST_STATE_BOTCHED)),game_text(modern_logbook_state_label(QUEST_STATE_MENTIONED))};
        float width=(book.w-190)/5;
        for(int i=0;i<5;i++)button((SDL_FRect){book.x+15+i*width,filter_y,width-6,30},210+i,filters[i],-1,quest_filter==i,true);
    }
    if(symbol_hint){
        float width=fminf(canvas_w-16,text_measure(0,symbol_hint)+36);
        SDL_FRect tip={fmaxf(8,fminf(canvas_w-width-8,symbol_hover.x)),symbol_hover.y+32,width,text_line_height()+12};
        hud_panel(tip);
        button_label(0,symbol_hint,(SDL_FRect){tip.x+12,tip.y+4,tip.w-24,tip.h-8},false,GOLD);
    }
}

static void ellipse(float cx,float cy,float rx,float ry,SDL_Color color)
{
    const int segments=64;
    SDL_Vertex vertices[66];int indices[192];
    SDL_FColor c={color.r/255.f,color.g/255.f,color.b/255.f,color.a/255.f};
    vertices[0]=(SDL_Vertex){{cx,cy},c,{0,0}};
    for(int i=0;i<=segments;i++) {
        float t=i*6.2831853f/segments;
        vertices[i+1]=(SDL_Vertex){{cx+cosf(t)*rx,cy+sinf(t)*ry},c,{0,0}};
        if(i<segments){indices[i*3]=0;indices[i*3+1]=i+1;indices[i*3+2]=i+2;}
    }
    SDL_RenderGeometry(renderer,NULL,vertices,segments+2,indices,segments*3);
}
/* Numeric resources stay complete even at large text sizes. */
static void gauge_value(float x,float y,int value,int maximum,bool fatigue)
{
    char number[64];snprintf(number,sizeof(number),"%d / %d",value,maximum);
    SDL_FRect plaque={x,y,94,24};
    fill(plaque,(SDL_Color){19,14,10,255});outline(plaque,(SDL_Color){119,89,45,255});
    float scale=fminf(1,fminf(88/fmaxf(1,text_measure(0,number)),20/fonts[0].size));
    float old_x,old_y;SDL_GetRenderScale(renderer,&old_x,&old_y);
    SDL_SetRenderScale(renderer,old_x*scale,old_y*scale);
    text_draw(0,number,(x+(94-text_measure(0,number)*scale)/2)/scale,
        (y+(24-fonts[0].size*scale)/2)/scale,GOLD);
    SDL_SetRenderScale(renderer,old_x,old_y);
    if(inside((SDL_FRect){x,y-88,94,112},mouse_x,mouse_y)) {
        char hint[256];snprintf(hint,sizeof(hint),"%s : %d / %d",character_text(fatigue?107:106),value,maximum);
        hud_control_hint(hint,(SDL_FRect){x,y-88,94,112},x+47,540);
    }
}

static void gauge(float x,float y,int value,int maximum,bool fatigue)
{
    if(drawing_hud && hud_atlas) {
        float left=x-(fatigue?915:27),base=y-9;
        float gx=left+((fatigue?1432:59)-15)*980.f/1508;
        float gy=base+(418-366)*116.f/282,gw=44*980.f/1508,gh=156*116.f/282;
        float amount=fmaxf(0,fminf(1,maximum>0?(float)value/maximum:0));
        fill((SDL_FRect){gx,gy,gw,gh},(SDL_Color){16,20,24,255});
        fill((SDL_FRect){gx,gy+gh*(1-amount),gw,gh*amount},fatigue?(SDL_Color){22,65,160,255}:(SDL_Color){150,25,30,255});
        for(int i=0;i<16;i++) {
            float sheen=powf(sinf(i/15.f*3.14159f),.65f);
            SDL_Color c=fatigue?(SDL_Color){(Uint8)(13+18*sheen),(Uint8)(38+60*sheen),(Uint8)(90+110*sheen),255}:
                (SDL_Color){(Uint8)(65+125*sheen),(Uint8)(10+26*sheen),(Uint8)(17+25*sheen),255};
            fill((SDL_FRect){gx+i*gw/16,gy+gh*(1-amount),gw/16+.1f,gh*amount},c);
        }
        if(amount>0)ellipse(gx+gw/2,gy+gh*(1-amount),gw/2,1.5f,fatigue?(SDL_Color){96,164,226,255}:(SDL_Color){227,100,97,255});
        fill((SDL_FRect){gx+3,gy+2,1.5f,gh-4},(SDL_Color){237,241,230,75});
        gauge_value(left+(fatigue?884:2),base+88,value,maximum,fatigue);
        return;
    }
    float cx=x+20,top=y+9,h=68;
    float amount=fmaxf(0,fminf(1,maximum>0?(float)value/maximum:0));
    ellipse(cx,top+h+8,26,7,(SDL_Color){0,0,0,150});
    /* Turned brass shoulders, a dark glass cavity and slender retaining rods. */
    fill((SDL_FRect){cx-22,top-1,44,h+3},(SDL_Color){25,19,15,255});
    for(int i=0;i<40;i++) {
        float sheen=sinf(i/39.f*3.14159f);
        fill((SDL_FRect){cx-20+i,top,1,h},(SDL_Color){(Uint8)(14+sheen*10),(Uint8)(17+sheen*12),(Uint8)(21+sheen*16),255});
    }
    float liquid=top+h-h*amount;
    for(int i=0;i<36;i++) {
        float sheen=powf(sinf(i/35.f*3.14159f),.65f);
        SDL_Color color=fatigue?(SDL_Color){(Uint8)(13+18*sheen),(Uint8)(38+60*sheen),(Uint8)(90+110*sheen),255}:
            (SDL_Color){(Uint8)(65+125*sheen),(Uint8)(10+26*sheen),(Uint8)(17+25*sheen),255};
        fill((SDL_FRect){cx-18+i,liquid,1,h*amount},color);
    }
    if(amount>0)ellipse(cx,liquid,18,2,fatigue?(SDL_Color){96,164,226,255}:(SDL_Color){227,100,97,255});
    fill((SDL_FRect){cx-13,top+3,2,h-6},(SDL_Color){237,241,230,95});
    fill((SDL_FRect){cx-9,top+3,1,h-6},(SDL_Color){237,241,230,35});
    for(int side=-1;side<=1;side+=2) {
        fill((SDL_FRect){cx+side*22-2,top,4,h},(SDL_Color){78,56,29,255});
        fill((SDL_FRect){cx+side*22-1,top,1,h},(SDL_Color){215,185,111,255});
    }
    for(int end=0;end<2;end++) {
        float yy=end?top+h-1:top-7;
        for(int i=0;i<8;i++) {
            int light=i<3?160+i*24:220-(i-3)*32;
            fill((SDL_FRect){cx-24,yy+i,48,1},(SDL_Color){(Uint8)light,(Uint8)(light*.78f),(Uint8)(light*.41f),255});
        }
        ellipse(cx,yy,24,3,(SDL_Color){178,141,73,255});
    }
    ellipse(cx,top-10,12,3,(SDL_Color){125,91,44,255});
    fill((SDL_FRect){cx-10,top-14,20,4},(SDL_Color){175,140,73,255});
    gauge_value(cx-47,y+87,value,maximum,fatigue);
}

static void draw_experience_gauge(int64_t actor,SDL_FRect rect)
{
    bool capped=stat_level_get(actor,STAT_LEVEL)>=level_maximum();
    int progress=capped?1000:level_progress_towards_next_level(actor);
    if(progress<0)progress=0;
    if(progress>1000)progress=1000;
    if(hud_atlas) {
        float sx=hud_atlas_width/1536,sy=hud_atlas_height/1024;
        texture_frame(hud_atlas,(SDL_FRect){385*sx,790*sy,465*sx,138*sy},rect,22*sx,22*sy,3);
    } else {
        fill(rect,(SDL_Color){65,46,25,255});outline(rect,MUTED);
    }
    SDL_FRect track={rect.x+5,rect.y+4,rect.w-10,rect.h-8};
    fill(track,(SDL_Color){19,12,10,255});
    float cell_width=track.w/10;
    for(int i=0;i<10;i++) {
        float amount=fmaxf(0,fminf(1,progress/100.f-i));
        SDL_FRect cell={track.x+i*cell_width+1,track.y,cell_width-2,track.h};
        fill(cell,(SDL_Color){42,23,19,255});
        if(amount>0) {
            cell.w*=amount;
            int rows=SDL_max(1,(int)floorf(cell.h*density));
            for(int row=0;row<rows;row++) {
                float sheen=sinf((row+.5f)/rows*3.14159f);
                SDL_Color color={(Uint8)(75+115*sheen),(Uint8)(12+24*sheen),(Uint8)(17+25*sheen),255};
                fill((SDL_FRect){cell.x,cell.y+row*cell.h/rows,cell.w,cell.h/rows+.1f},color);
            }
            rule(cell.x,cell.y,cell.w,(SDL_Color){206,91,78,255});
        }
    }
    if(inside(rect,mouse_x,mouse_y)) {
        char hint[256];int xp=stat_level_get(actor,STAT_EXPERIENCE_POINTS);
        if(capped)snprintf(hint,sizeof(hint),"%s : %d (100%%)",game_text(stat_name(STAT_EXPERIENCE_POINTS)),xp);
        else snprintf(hint,sizeof(hint),"%s : %d / %d (%.1f%%)",game_text(stat_name(STAT_EXPERIENCE_POINTS)),
            xp,xp+level_experience_points_to_next_level(actor),progress/10.f);
        hud_control_hint(hint,rect,rect.x+rect.w/2,canvas_w-24);
    }
}

static int menu_paragraph(const char* text,SDL_FRect rect,int offset,SDL_Color color);
static int menu_paragraph_aligned(const char* text,SDL_FRect rect,int offset,SDL_Color color,bool align_center);
static int text_paragraph(int font,float line_height,const char* text,SDL_FRect rect,int offset,SDL_Color color,bool align_center);
static void draw_portrait(int number,SDL_FRect rect);
static bool hud_region(float x,float y);
static SDL_FRect bottom_bar_rect(float x,float y,float w,float h);
static SDL_FRect bottom_bar_message_rect(void);

static bool hud_message_visible(void)
{
    return *message_text && SDL_GetTicks()-message_time
        < (text_measure(0,message_text)>475 ? 4000 : 12000);
}

static bool hud_message_expanded(void)
{
    if(!hud_message_visible())return false;
    SDL_FRect content=bottom_bar_message_rect();
    return menu_paragraph(message_text,(SDL_FRect){0,0,content.w,0},0,GOLD)*text_line_height()>content.h;
}

static void draw_hud_message(void)
{
    float width=fminf(940,canvas_w-80);
    SDL_FRect content={(canvas_w-width)/2+16,0,width-32,0};
    int rows=menu_paragraph(message_text,content,0,GOLD);
    content.h=rows*text_line_height();
    content.y=bottom_bar_rect(0,0,0,0).y-28-content.h;
    SDL_FRect box={content.x-16,content.y-12,width,content.h+24};
    hud_panel(box);
    menu_paragraph(message_text,content,0,GOLD);
}


#include "modern_top_bar.inc"

#include "modern_bottom_bar.inc"

static void draw_hud(void)
{
    bool controls_enabled=intgame_mode_get()!=INTGAME_MODE_DIALOG;
    draw_top_bar(controls_enabled);
    int64_t pc=combat_input_actor();
    if(!pc)pc=player_get_local_pc_obj();
    draw_bottom_bar(pc,controls_enabled,false);
}

static bool visible(void)
{
    return enabled && in_game && !mainmenu_ui_is_active() && player_get_local_pc_obj()!=OBJ_HANDLE_NULL;
}

static bool native_menu(void)
{
    if (enabled && confirming_menu) return true;
    if (!enabled || menu_suspended || !mainmenu_ui_is_active()) return false;
    if (slide_ui_is_active()) return false;
    MainMenuWindowType type = mainmenu_ui_window_type_get();
    return type == MM_WINDOW_NEW_CHAR || type == MM_WINDOW_PREGEN_CHAR
        || type == MM_WINDOW_LOAD_GAME || type == MM_WINDOW_SAVE_GAME || type == MM_WINDOW_CHAREDIT
        || type == MM_WINDOW_MAINMENU || type == MM_WINDOW_SINGLE_PLAYER
        || type == MM_WINDOW_PICK_NEW_OR_PREGEN || type == MM_WINDOW_26
        || type == MM_WINDOW_MAINMENU_IN_PLAY || type == MM_WINDOW_MAINMENU_IN_PLAY_LOCKED
        || type == MM_WINDOW_OPTIONS;
}

bool modern_ui_menu_suspend(bool suspend)
{
    bool previous=menu_suspended;
    if(suspend) modern_graphics_cancel();
    menu_suspended=suspend;
    return previous;
}

static void menu_button_sound(int action,TigButtonState state)
{
    if(!native_menu() || confirming_menu)return;
    MainMenuWindowInfo* info=sub_5496C0(mainmenu_ui_window_type_get());
    int index=action-500;
    if(index<0 || index>=info->num_buttons)return;
    bool hidden=true;
    tig_button_is_hidden(info->buttons[index].button_handle,&hidden);
    TigButtonData data;
    if(hidden || tig_button_data(info->buttons[index].button_handle,&data)!=TIG_OK)return;
    int sound=-1;
    switch(state) {
    case TIG_BUTTON_STATE_PRESSED:sound=data.mouse_down_snd_id;break;
    case TIG_BUTTON_STATE_RELEASED:sound=data.mouse_up_snd_id;break;
    case TIG_BUTTON_STATE_MOUSE_INSIDE:sound=data.mouse_enter_snd_id;break;
    case TIG_BUTTON_STATE_MOUSE_OUTSIDE:sound=data.mouse_exit_snd_id;break;
    }
    if(sound>=0) {
        tig_sound_quick_play(sound);
        if(state==TIG_BUTTON_STATE_MOUSE_INSIDE)
            modern_pad_menu_pulse(&gamepad);
    }
}

static void menu_hover_sound(int action)
{
    if(action==menu_hovered_action)return;
    menu_button_sound(menu_hovered_action,TIG_BUTTON_STATE_MOUSE_OUTSIDE);
    menu_hovered_action=action;
    menu_button_sound(action,TIG_BUTTON_STATE_MOUSE_INSIDE);
}

static void menu_button(SDL_FRect rect, int action, const char* label, bool available)
{
    button(rect, action, "", -1, false, available);
    if(ornate_menu_style()) {
        main_menu_label(rect,label,menu_control_color(rect,false,available),available && pressed_action==action,false);
        return;
    }
    if(control_symbol(rect,label,available,inside(rect,mouse_x,mouse_y)))return;
    button_label(MENU_BUTTON_FONT,label,(SDL_FRect){rect.x+10,rect.y+3,rect.w-20,rect.h-6},true,
        menu_control_color(rect,false,available));
}

static void draw_menu_background(void)
{
    fill((SDL_FRect){0,0,canvas_w,canvas_h}, (SDL_Color){0,0,0,255});
    if (menu_background) {
        float scale=fminf(canvas_w/menu_background_width,canvas_h/menu_background_height);
        SDL_FRect rect={(canvas_w-menu_background_width*scale)/2,
            (canvas_h-menu_background_height*scale)/2,
            menu_background_width*scale,menu_background_height*scale};
        SDL_RenderTexture(renderer,menu_background,NULL,&rect);
    }
}

/* Localized engine strings are converted only at the presentation boundary. */
static const char* game_text(const char* source)
{
    static char buffers[16][8192];
    static unsigned next;
    char* result=buffers[next++%16];
    result[0]=0;from_game(source,result,8192);
    return result;
}

#include "modern_aid.inc"

static const char* menu_text(int number)
{
    MesFileEntry entry={0};entry.num=number;
    mes_get_msg(mainmenu_ui_mes_file(),&entry);
    return game_text(entry.str);
}

static SDL_FRect main_menu_bounds(void)
{
    float scale=fminf(canvas_w/1672.0f,canvas_h/941.0f);
    return (SDL_FRect){(canvas_w-1672*scale)/2,(canvas_h-941*scale)/2,1672*scale,941*scale};
}

static SDL_FRect main_menu_plaque(SDL_FRect bounds,int index)
{
    static const float rows[]={333,432,530,628};
    float scale=bounds.w/1672;
    return (SDL_FRect){bounds.x+662*scale,bounds.y+rows[index]*scale,348*scale,83*scale};
}

static void main_menu_label(SDL_FRect rect,const char* label,SDL_Color color,bool pressed,bool title)
{
    NativeFont* font=&fonts[4];
    float top=font->size,bottom=0,width=text_measure(4,label);
    if(!font->texture || width<=0)return;
    for(const char* p=label;*p;) {
        int c=codepoint(&p);stbtt_packedchar* g=&font->glyphs[c-GLYPH_FIRST];
        if(g->y1>g->y0){top=fminf(top,font->size+g->yoff/font->density);bottom=fmaxf(bottom,font->size+g->yoff2/font->density);}
    }
    if(bottom<=top)return;
    float requested=title?1:text_scale/100.0f;
    float scale=fminf(requested*42/font->size,
        fminf((rect.w-rect.h*.65f)/width,rect.h*.46f*requested/(bottom-top)));
    float x=rect.x+(rect.w-width*scale)/2;
    float y=rect.y+(rect.h-(bottom-top)*scale)/2-top*scale+(pressed?1:0);
    for(int pass=0;pass<2;pass++) {
        SDL_SetTextureColorMod(font->texture,pass?color.r:12,pass?color.g:7,pass?color.b:3);
        SDL_SetTextureAlphaMod(font->texture,pass?color.a:220);
        float pen=x;
        for(const char* p=label;*p;) {
            int c=codepoint(&p);stbtt_packedchar* g=&font->glyphs[c-GLYPH_FIRST];
            SDL_FRect src={g->x0,g->y0,g->x1-g->x0,g->y1-g->y0};
            SDL_FRect dst={pen+g->xoff/font->density*scale,
                y+(font->size+g->yoff/font->density)*scale+(pass?0:1.5f),
                (g->xoff2-g->xoff)/font->density*scale,(g->yoff2-g->yoff)/font->density*scale};
            SDL_RenderTexture(renderer,font->texture,&src,&dst);
            pen+=g->xadvance/font->density*scale;
        }
    }
}

#include "modern_credits.inc"

static bool draw_main_menu(void)
{
    MainMenuWindowInfo* info=sub_5496C0(MM_WINDOW_MAINMENU);
    if(!main_menu_texture || !fonts[4].texture || info->num_buttons!=4)return false;
    SDL_FRect bounds=main_menu_bounds();
    fill((SDL_FRect){0,0,canvas_w,canvas_h},(SDL_Color){0,0,0,255});
    SDL_RenderTexture(renderer,main_menu_texture,NULL,&bounds);
    for(int i=0;i<4;i++) {
        bool hidden=true;
        tig_button_is_hidden(info->buttons[i].button_handle,&hidden);
        SDL_FRect rect=main_menu_plaque(bounds,i);
        bool hover=!hidden && inside(rect,mouse_x,mouse_y);
        bool pressed=hover && pressed_action==500+i;
        SDL_FRect src={662,432,348,83};
        src.x*=main_menu_width/1672;src.w*=main_menu_width/1672;
        src.y*=main_menu_height/941;src.h*=main_menu_height/941;
        Uint8 shade=hidden?115:pressed?185:255;
        SDL_SetTextureColorMod(main_menu_texture,shade,shade,shade);
        SDL_RenderTexture(renderer,main_menu_texture,&src,&rect);
        SDL_SetTextureColorMod(main_menu_texture,255,255,255);
        SDL_Color color=hidden?MUTED:hover?UI_RED:(SDL_Color){244,225,184,255};
        main_menu_label(rect,menu_text(info->num+i),color,pressed,false);
        if(button_count<MAX_BUTTONS)buttons[button_count++]=(Button){rect,500+i,!hidden};
    }
    return true;
}

static bool tutorial_available;

static bool draw_navigation_menu(MainMenuWindowType type)
{
    if(!ornate_menu_style())return false;
    bool pause=type==MM_WINDOW_MAINMENU_IN_PLAY || type==MM_WINDOW_MAINMENU_IN_PLAY_LOCKED || type==MM_WINDOW_26;
    MainMenuWindowInfo* info=sub_5496C0(type);
    SDL_FRect bounds=main_menu_bounds();float scale=bounds.w/1672;
    fill((SDL_FRect){0,0,canvas_w,canvas_h},(SDL_Color){0,0,0,255});
    SDL_RenderTexture(renderer,single_player_texture,NULL,&bounds);
    SDL_FRect title={bounds.x+640*scale,bounds.y+162*scale,392*scale,83*scale};
    main_menu_label(title,menu_text(pause?4000:type==MM_WINDOW_SINGLE_PLAYER?10:50),GOLD,false,true);
    bool replay=tutorial_available && type==MM_WINDOW_SINGLE_PLAYER;
    float first=296+(5-info->num_buttons-(int)replay)*42;
    if(replay) {
        SDL_FRect rect={bounds.x+645*scale,bounds.y+first*scale,382*scale,72*scale};
        menu_button(rect,680,tr("Tutoriel","Tutorial"),true);
        first+=84;
    }
    for(int i=0;i<info->num_buttons;i++) {
        int index=pause?(i==0?info->num_buttons-1:i-1):i;
        bool hidden=true;tig_button_is_hidden(info->buttons[index].button_handle,&hidden);
        SDL_FRect rect={bounds.x+645*scale,bounds.y+(first+i*84)*scale,382*scale,72*scale};
        int label=pause && i==0?34:info->num+index+(type==MM_WINDOW_26 && index>=1?1:0);
        bool saving=info->buttons[index].field_10==MM_WINDOW_SAVE_GAME;
        menu_button(rect,500+index,menu_text(label),!hidden && !(saving && modern_tutorial_active()));
    }
    return true;
}

static const char* character_text(int number)
{
    const char* result=game_text(modern_charedit_text(number));
    char* newline=strpbrk((char*)result,"\r\n");
    if(newline) *newline=0;
    return result;
}

static bool name_focused, name_replace, derived_stats;
static int description_tab=2, description_scroll, description_max;
static int save_page, sheet_category, sheet_page, sheet_selected;
static SDL_Texture *portrait_texture, *save_texture;
static int portrait_number=-1, thumbnail_index=-2;
static float portrait_width, portrait_height, thumbnail_width, thumbnail_height;

static SDL_Texture* texture_from_buffer(TigVideoBuffer* buffer, float* width, float* height)
{
    if(!buffer || tig_video_buffer_lock(buffer)!=TIG_OK) return NULL;
    TigVideoBufferData data;
    SDL_Texture* texture=NULL;
    if(tig_video_buffer_data(buffer,&data)==TIG_OK && data.width>0 && data.height>0) {
        Uint32* pixels=malloc((size_t)data.width*data.height*sizeof(*pixels));
        if(pixels) {
            for(int y=0;y<data.height;y++) for(int x=0;x<data.width;x++)
                pixels[y*data.width+x]=((Uint32*)((unsigned char*)data.pixels+y*data.pitch))[x]|0xFF000000;
            texture=rgba_texture(data.width,data.height,pixels);
            *width=data.width;*height=data.height;free(pixels);
        }
    }
    tig_video_buffer_unlock(buffer);
    return texture;
}

static void fitted_texture(SDL_Texture* texture,float width,float height,SDL_FRect rect)
{
    if(!texture || width<=0 || height<=0) return;
    float scale=fminf(rect.w/width,rect.h/height);
    rect.x+=(rect.w-width*scale)/2;rect.y+=(rect.h-height*scale)/2;
    rect.w=width*scale;rect.h=height*scale;
    SDL_RenderTexture(renderer,texture,NULL,&rect);
}

static void draw_portrait(int number,SDL_FRect rect)
{
    if(number!=portrait_number) {
        SDL_DestroyTexture(portrait_texture);portrait_texture=NULL;portrait_number=number;
        char path[260];portrait_path(number,path,sizeof(path),128);
        TigVideoBuffer* buffer=NULL;
        int result=*path ? tig_video_buffer_load_from_bmp(path,&buffer,1) : -1;
        if(result!=TIG_OK) {
            portrait_path(number,path,sizeof(path),64);
            result=*path ? tig_video_buffer_load_from_bmp(path,&buffer,1) : -1;
        }
        if(result==TIG_OK) {
            portrait_texture=texture_from_buffer(buffer,&portrait_width,&portrait_height);
            tig_video_buffer_destroy(buffer);
        }
    }
    fill(rect,(SDL_Color){17,12,9,255});outline(rect,GOLD);
    rect.x+=5;rect.y+=5;rect.w-=10;rect.h-=10;
    fitted_texture(portrait_texture,portrait_width,portrait_height,rect);
}

/* Wrap at Unicode character boundaries, preserving text and explicit newlines.
 * Return the full line count so long translations remain reachable by scrolling. */
static int text_paragraph(int font,float line_height,const char* text,SDL_FRect rect,int offset,SDL_Color color,bool align_center)
{
    int row=0, visible_rows=rect.h>0?SDL_max(1,(int)(rect.h/line_height)):0;
    while(*text) {
        while(*text==' ' || *text=='\t' || *text=='\r') text++;
        if(!*text) break;
        const char *start=text,*scan=text,*space=NULL;
        float width=0;char line[1024];
        while(*scan && *scan!='\n') {
            const char* before=scan;int c=codepoint(&scan);
            float next=fonts[font].glyphs[c-GLYPH_FIRST].xadvance/fonts[font].density;
            if((width+next>rect.w || scan-start>1000) && before>start) {scan=space && space>start ? space : before;break;}
            if(*before==' ') space=before;
            width+=next;
        }
        size_t length=(size_t)(scan-start);
        memcpy(line,start,length);line[length]=0;
        if(row>=offset && row<offset+visible_rows) {
            float x=align_center?rect.x+(rect.w-text_measure(font,line))/2:rect.x;
            text_draw(font,line,x,rect.y+(row-offset)*line_height,color);
        }
        row++;text=scan;
        if(*text=='\n') text++;
    }
    return row;
}

static int menu_paragraph_aligned(const char* text,SDL_FRect rect,int offset,SDL_Color color,bool align_center)
{return text_paragraph(1,text_line_height(),text,rect,offset,color,align_center);}

static int menu_paragraph(const char* text,SDL_FRect rect,int offset,SDL_Color color)
{return menu_paragraph_aligned(text,rect,offset,color,false);}

static void description_panel(const char* text,SDL_FRect rect)
{
    fill(rect,(SDL_Color){20,14,10,210});outline(rect,(SDL_Color){116,85,43,255});
    SDL_FRect content={rect.x+20,rect.y+16,rect.w-82,rect.h-28};
    int rows=menu_paragraph(text,content,description_scroll,GOLD);
    description_max=rows-(int)(content.h/text_line_height());if(description_max<0)description_max=0;
    if(description_scroll>description_max)description_scroll=description_max;
    menu_button((SDL_FRect){rect.x+rect.w-49,rect.y+12,36,46},540,"^",description_scroll>0);
    menu_button((SDL_FRect){rect.x+rect.w-49,rect.y+rect.h-58,36,46},541,"v",description_scroll<description_max);
}

static void text_in_button(SDL_FRect rect,int action,const char* label,bool selected,bool available)
{
    button(rect,action,"",-1,selected,available);
    button_label(MENU_BUTTON_FONT,label,(SDL_FRect){rect.x+12,rect.y+3,rect.w-24,rect.h-6},true,
        menu_control_color(rect,selected,available));
}

// Shared columns keep labels, values and their hit areas aligned on every tab.
static void option_button(SDL_FRect r,int action,const char* label,bool selected,bool available)
{
    button(r,action,"",-1,selected,available);
    button_label(MENU_BUTTON_FONT,label,(SDL_FRect){r.x+8,r.y+3,r.w-16,r.h-6},true,
        menu_control_color(r,selected,available));
}

static float option_label_width(float w)
{
    return fminf(300,w*.45f);
}

static void option_row(float x,float y,float w,const char* label,bool enabled)
{
    button_label(1,label,(SDL_FRect){x,y,option_label_width(w)-12,42},false,enabled?GOLD:MUTED);
    rule(x,y+44,w,(SDL_Color){104,78,48,110});
}

static void option_choice(float x,float y,float w,const char* label,const char* value,
    int left,int right,bool less,bool more,bool enabled)
{
    option_row(x,y,w,label,enabled);
    float label_width=option_label_width(w);
    float cx=x+label_width,cw=fminf(355,w-label_width);
    button((SDL_FRect){cx,y+3,36,36},left,"<",-1,false,less);
    button_label(1,value,(SDL_FRect){cx+40,y,cw-80,42},true,enabled?(SDL_Color){240,224,191,255}:MUTED);
    button((SDL_FRect){cx+cw-36,y+3,36,36},right,">",-1,false,more);
}

static void option_section(float x,float y,float w,const char* title)
{
    button_label(2,title,(SDL_FRect){x,y-4,w,33},false,GOLD);
    rule(x,y+31,w,(SDL_Color){151,114,65,210});
}

#include "modern_keys.inc"

#include "modern_background.inc"
#include "modern_portrait_import.inc"

static void draw_character_menu(void)
{
    portrait_editor_poll();
    ModernCharacter c;if(!modern_mainmenu_character(&c,description_tab))return;
    if(portrait_editor.active) {
        if(c.editable && c.object==portrait_editor.object){draw_portrait_editor();return;}
        portrait_editor_close();
    }
    float w=fminf(1360,canvas_w-40),h=800,x=(canvas_w-w)/2,y=(canvas_h-h)/2;
    frame((SDL_FRect){x,y,w,h});
    centered(3,menu_text(c.editable?421:420),canvas_w/2,y+22,GOLD);
    rule(x+30,y+75,w-60,MUTED);
    float left=x+30,lw=360,right=left+lw+35,rw=w-lw-95;
    if(background_editor && c.editable) {
        draw_portrait(c.portrait,(SDL_FRect){left+98,y+97,164,164});
        text_draw(2,game_text(c.name),left,y+303,GOLD);
        text_draw(0,tr("Nom de l’antécédent","Background name"),left,y+360,MUTED);
        text_in_button((SDL_FRect){left,y+389,lw,58},589,background_title,background_text_field==1,true);
        text_draw(0,tr("Histoire personnelle","Personal history"),left,y+469,MUTED);
        draw_background_history(left,y+500,lw);
        draw_background_editor(&c,right,y+92,rw);
        return;
    }
    draw_portrait(c.portrait,(SDL_FRect){left+98,y+97,164,164});
    menu_button((SDL_FRect){left,y+153,66,52},502,"<",true);
    menu_button((SDL_FRect){left+lw-66,y+153,66,52},503,">",true);
    if(!c.editable) {
        char count[32];snprintf(count,sizeof(count),"%d / %d",c.index,c.count);
        centered(0,count,left+lw/2,y+269,MUTED);
    }
    char name[160];SDL_strlcpy(name,game_text(c.name),sizeof(name));
    if(name_focused && !name_replace && (SDL_GetTicks()/500)%2==0)SDL_strlcat(name," |",sizeof(name));
    text_in_button((SDL_FRect){left,y+303,lw,58},522,name,name_focused,c.editable);
    if(c.editable) menu_button((SDL_FRect){left,y+267,lw,30},512,tr("Importer un portrait…","Import portrait…"),true);
    text_draw(0,character_text(5),left,y+386,MUTED);
    text_in_button((SDL_FRect){left+48,y+412,lw-96,52},530,game_text(c.gender),description_tab==0,true);
    if(c.editable) {
        menu_button((SDL_FRect){left,y+412,42,52},520,"<",c.gender_editable);
        menu_button((SDL_FRect){left+lw-42,y+412,42,52},521,">",c.gender_editable);
    }
    text_draw(0,menu_text(745),left,y+478,MUTED);
    text_in_button((SDL_FRect){left+48,y+504,lw-96,52},531,game_text(c.race),description_tab==1,true);
    if(c.editable) {
        menu_button((SDL_FRect){left,y+504,42,52},504,"<",true);
        menu_button((SDL_FRect){left+lw-42,y+504,42,52},505,">",true);
    }
    text_draw(0,menu_text(800),left,y+570,MUTED);
    char personal_title[96],personal_story[1024];
    bool personal=background_profile_read(c.object,personal_title,sizeof(personal_title),personal_story,sizeof(personal_story));
    text_in_button((SDL_FRect){left+48,y+596,lw-96,72},532,personal?personal_title:game_text(c.background),description_tab==2,true);
    if(c.editable) {
        menu_button((SDL_FRect){left,y+606,42,52},506,"<",true);
        menu_button((SDL_FRect){left+lw-42,y+606,42,52},507,">",true);
    }
    if(c.editable) menu_button((SDL_FRect){left,y+675,lw,32},588,tr("Personnaliser…","Customize…"),true);
    text_in_button((SDL_FRect){right,y+92,rw/2-8,44},533,menu_text(739),!derived_stats,true);
    text_in_button((SDL_FRect){right+rw/2,y+92,rw/2,44},534,character_text(7),derived_stats,true);
    const int stats[]={STAT_STRENGTH,STAT_CONSTITUTION,STAT_DEXTERITY,STAT_BEAUTY,
        STAT_INTELLIGENCE,STAT_WILLPOWER,STAT_PERCEPTION,STAT_CHARISMA};
    for(int i=0;i<8;i++) {
        float sx=right+(i/4)*rw/2,sy=y+145+(i%4)*39;
        int stat=derived_stats?STAT_CARRY_WEIGHT+i:stats[i];
        char value[32];snprintf(value,sizeof(value),"%d",stat_level_get(c.object,stat));
        text_draw(derived_stats?0:1,game_text(stat_name(stat)),sx,sy,GOLD);
        text_draw(2,value,sx+rw/2-55,sy,GOLD);
    }
    const char* heading=personal && description_tab==2?menu_text(800):c.description_kind==0?character_text(5):c.description_kind==1?menu_text(745):menu_text(800);
    text_draw(2,heading,right,y+325,GOLD);
    char personal_description[8192];
    if(personal && description_tab==2)snprintf(personal_description,sizeof(personal_description),"%s\n%s",personal_title,personal_story);
    description_panel(personal && description_tab==2?personal_description:game_text(c.description),(SDL_FRect){right,y+368,rw,300});
    if(background_pending_profile.active && background_pending_profile.object==c.object)
        text_draw(0,tr("Texte non enregistré : vérifiez le dossier modern-ui et réessayez.",
            "Text not saved: check the modern-ui folder and try again."),right,y+683,GOLD);
    else if(background_loadout.failed && background_loadout.object==c.object)
        text_draw(0,tr("Équipement impossible à ajouter : réduisez les quantités et réessayez.",
            "Could not add equipment: reduce quantities and try again."),right,y+683,GOLD);
    menu_button((SDL_FRect){left,y+716,280,54},501,menu_text(7002),true);
    bool valid=!c.editable || (*c.name && strcmp(game_text(c.name),menu_text(500))!=0);
    menu_button((SDL_FRect){x+w-310,y+716,280,54},500,menu_text(7003),valid);
}

static void draw_load_menu(void)
{
    bool saving=mainmenu_ui_window_type_get()==MM_WINDOW_SAVE_GAME;
    MainMenuWindowInfo* info=sub_5496C0(saving?MM_WINDOW_SAVE_GAME:MM_WINDOW_LOAD_GAME);
    float w=fminf(1360,canvas_w-40),h=800,x=(canvas_w-w)/2,y=(canvas_h-h)/2;
    frame((SDL_FRect){x,y,w,h});
    centered(3,menu_text(saving?7021:7020),canvas_w/2,y+22,GOLD);
    rule(x+30,y+75,w-60,MUTED);
    float left=x+30,lw=w*.39f,right=left+lw+30,rw=w-lw-90;
    int pages=(info->cnt+7)/8;if(pages<1)pages=1;
    if(save_page>=pages)save_page=pages-1;
    for(int row=0;row<8;row++) {
        int index=save_page*8+row;if(index>=info->cnt)break;
        text_in_button((SDL_FRect){left,y+104+row*62,lw,54},550+row,
            game_text(modern_mainmenu_save_name(index)),info->selected_index==index,true);
    }
    if(!info->cnt) centered(1,menu_text(5005),left+lw/2,y+290,MUTED);
    menu_button((SDL_FRect){left,y+632,65,48},560,"<",save_page>0);
    menu_button((SDL_FRect){left+lw-65,y+632,65,48},561,">",save_page+1<pages);
    char count[64];snprintf(count,sizeof(count),"%d / %d",save_page+1,pages);
    centered(0,count,left+lw/2,y+645,MUTED);
    const GameSaveInfo* save=modern_mainmenu_save_info();
    if(thumbnail_index!=info->selected_index) {
        SDL_DestroyTexture(save_texture);save_texture=NULL;thumbnail_index=info->selected_index;
        if(save)save_texture=texture_from_buffer(save->thumbnail_video_buffer,&thumbnail_width,&thumbnail_height);
    }
    SDL_FRect preview={right,y+104,rw,300};
    if(saving && info->selected_index==0) {
        int64_t pc=player_get_local_pc_obj();
        if(pc) {
            draw_portrait(portrait_get(pc),(SDL_FRect){right+rw/2-100,y+110,200,200});
            char name[2048];object_examine(pc,pc,name);
            centered(2,game_text(name),right+rw/2,y+334,GOLD);
            char level[160];snprintf(level,sizeof(level),"%s : %d",game_text(stat_name(STAT_LEVEL)),stat_level_get(pc,STAT_LEVEL));
            centered(1,level,right+rw/2,y+374,MUTED);
        }
    } else {
        fill(preview,(SDL_Color){15,10,8,255});
        fitted_texture(save_texture,thumbnail_width,thumbnail_height,preview);outline(preview,MUTED);
    }
    if(save) {
        text_draw(2,game_text(save->pc_name),right,y+422,GOLD);
        char level[160],date[80],time[80];
        snprintf(level,sizeof(level),"%s : %d",game_text(stat_name(STAT_LEVEL)),save->pc_level);
        text_draw(1,level,right,y+462,GOLD);
        text_draw(1,game_text(modern_mainmenu_save_location()),right,y+498,GOLD);
        DateTime saved_time=save->datetime;
        datetime_format_date(&saved_time,date,sizeof(date));datetime_format_time(&saved_time,time,sizeof(time));
        char when[180];snprintf(when,sizeof(when),"%s  %s",date,time);
        text_draw(0,game_text(when),right,y+535,MUTED);
        menu_paragraph(game_text(save->description),(SDL_FRect){right,y+574,rw,81},0,GOLD);
        if(!saving && save->version!=25)text_draw(1,menu_text(5004),right,y+666,(SDL_Color){230,120,95,255});
    }
    if(saving && info->selected_index==0) {
        text_draw(1,menu_text(2210),right,y+434,GOLD);
        SDL_FRect field={right,y+480,rw,58};
        char name[160];SDL_strlcpy(name,game_text(modern_mainmenu_save_description()),sizeof(name));
        if(name_focused && (SDL_GetTicks()/500)%2==0)SDL_strlcat(name," |",sizeof(name));
        text_in_button(field,522,name,name_focused,true);
    }
    menu_button((SDL_FRect){left,y+716,230,54},501,menu_text(54),true);
    text_in_button((SDL_FRect){x+w/2-220,y+716,440,54},502,menu_text(7022),false,info->selected_index>=(saving?1:0));
    menu_button((SDL_FRect){x+w-260,y+716,230,54},500,menu_text(saving?7021:7020),saving?info->selected_index>=0:save && save->version==25);
}

static const int sheet_stats[]={-1,-1,STAT_STRENGTH,STAT_CONSTITUTION,STAT_DEXTERITY,STAT_BEAUTY,
    STAT_INTELLIGENCE,STAT_WILLPOWER,STAT_PERCEPTION,STAT_CHARISMA};
static const int sheet_skills[]={BASIC_SKILL_BOW,BASIC_SKILL_DODGE,BASIC_SKILL_MELEE,BASIC_SKILL_THROWING,
    BASIC_SKILL_BACKSTAB,BASIC_SKILL_PICK_POCKET,BASIC_SKILL_PROWLING,BASIC_SKILL_SPOT_TRAP,
    BASIC_SKILL_GAMBLING,BASIC_SKILL_HAGGLE,BASIC_SKILL_HEAL,BASIC_SKILL_PERSUATION,
    TECH_SKILL_REPAIR,TECH_SKILL_FIREARMS,TECH_SKILL_PICK_LOCKS,TECH_SKILL_DISARM_TRAPS};

static void sheet_item(int64_t obj,int category,int index,const char** name,const char** description,int* value)
{
    if(category==0) {
        *name=index<2?character_text(106+index):game_text(stat_name(sheet_stats[index]));
        *description=game_text(modern_charedit_text(index<2?106+index:107+index));
        *value=index==0?object_hp_max(obj):index==1?critter_fatigue_max(obj):stat_level_get(obj,sheet_stats[index]);
    } else if(category==1) {
        int skill=sheet_skills[index];
        *name=game_text(index<12?basic_skill_name(skill):tech_skill_name(skill));
        *description=game_text(index<12?basic_skill_description(skill):tech_skill_description(skill));
        *value=index<12?basic_skill_points_get(obj,skill):tech_skill_points_get(obj,skill);
    } else if(category==2) {
        *name=game_text(tech_discipline_name_get(index));*description=game_text(tech_discipline_description_get(index));
        *value=tech_degree_get(obj,index);
    } else {
        *name=game_text(spell_college_name(index));*description=game_text(spell_college_description(index));
        *value=spell_college_level_get(obj,index);
    }
}

#include "modern_sheet.inc"

static void draw_confirmation(void)
{
    float w=fminf(850,canvas_w-60), x=(canvas_w-w)/2, y=(canvas_h-340)/2;
    frame((SDL_FRect){x,y,w,340});
    centered(3,"Arcanum",canvas_w/2,y+28,GOLD);
    /* Wrap locally, without changing the journal's pagination. */
    char remaining[512];
    const char* cursor=confirmation_text;
    float line_y=y+99;
    while (*cursor && line_y<y+215) {
        SDL_strlcpy(remaining,cursor,sizeof(remaining));
        size_t end=strlen(remaining);
        while (end>0 && text_measure(1,remaining)>w-80) {
            char* space=strrchr(remaining,' ');
            if (!space) break;
            end=(size_t)(space-remaining);*space=0;
        }
        centered(1,remaining,canvas_w/2,line_y,GOLD);
        cursor+=end;
        while (*cursor==' ') cursor++;
        line_y+=31;
    }
    menu_button((SDL_FRect){x+40,y+251,(w-100)/2,54},450,menu_text(260),true);
    menu_button((SDL_FRect){x+60+(w-100)/2,y+251,(w-100)/2,54},451,menu_text(54),true);
}

bool modern_ui_confirm(const char* message)
{
    modern_graphics_cancel();
    from_game(message,confirmation_text,sizeof(confirmation_text));
    confirmation_choice=-1;confirming_menu=true;
    pending_action=-1;button_count=0;pressed_action=-1;click_captured=false;
    while (confirmation_choice<0) {
        tig_ping();
        pad_ui_tick();
        if (pending_action==450 || pending_action==451) {
            confirmation_choice=pending_action==450;
            pending_action=-1;
        }
        TigMessage msg;
        while (tig_message_dequeue(&msg)==TIG_OK) {
            if (msg.type==TIG_MESSAGE_QUIT) confirmation_choice=0;
            if (msg.type==TIG_MESSAGE_REDRAW) gamelib_redraw();
        }
        tig_window_display();
        SDL_Delay(1);
    }
    confirming_menu=false;button_count=0;
    return confirmation_choice==1;
}

#include "modern_tutorial.inc"

static void draw_menu(void)
{
    MainMenuWindowType type=mainmenu_ui_window_type_get();
    if(type==MM_WINDOW_MAINMENU && !confirming_menu && tutorial_invite){tutorial_draw_invite();return;}
    if(type==MM_WINDOW_MAINMENU && !confirming_menu && draw_main_menu())return;
    bool options = type == MM_WINDOW_OPTIONS;
    bool pause = type == MM_WINDOW_MAINMENU_IN_PLAY || type == MM_WINDOW_MAINMENU_IN_PLAY_LOCKED || type == MM_WINDOW_26;
    if((pause || type==MM_WINDOW_SINGLE_PLAYER || type==MM_WINDOW_PICK_NEW_OR_PREGEN) && !confirming_menu && draw_navigation_menu(type))return;
    draw_menu_background();
    if (confirming_menu) {draw_confirmation();return;}
    if(type==MM_WINDOW_NEW_CHAR || type==MM_WINDOW_PREGEN_CHAR) {draw_character_menu();return;}
    if(type==MM_WINDOW_LOAD_GAME || type==MM_WINDOW_SAVE_GAME) {draw_load_menu();return;}
    if(type==MM_WINDOW_CHAREDIT) {draw_character_sheet();return;}
    float w = options ? fminf(1010,canvas_w-32) : 610, h = options ? 830 : 660;
    float x = (canvas_w-w)/2, y = (canvas_h-h)/2;
    frame((SDL_FRect){x,y,w,h});
    centered(3, options ? menu_text(12) : "Arcanum Renaissance", canvas_w/2, y+33, GOLD);
    const char* subtitle=pause ? menu_text(4000) :
        type==MM_WINDOW_SINGLE_PLAYER ? menu_text(10) : type==MM_WINDOW_PICK_NEW_OR_PREGEN ? menu_text(50) : "";
    if (!options) {
        centered(0,subtitle,canvas_w/2,y+80,MUTED);
        rule(x+36,y+112,w-72,(SDL_Color){117,87,44,255});
        MainMenuWindowInfo* info=sub_5496C0(type);
        int count=info->num_buttons;
        bool replay=tutorial_available && type==MM_WINDOW_SINGLE_PLAYER;
        float first=y+144+(5-count-(int)replay)*35;
        if(replay) {
            menu_button((SDL_FRect){x+55,first,w-110,58},680,tr("Tutoriel","Tutorial"),true);
            first+=81;
        }
        for (int row=0;row<count;row++) {
            int index=pause ? (row==0 ? count-1 : row-1) : row;
            MesFileEntry entry={0};entry.num=info->num+index+(type==MM_WINDOW_26 && index>=1 ? 1 : 0);
            mes_get_msg(mainmenu_ui_mes_file(),&entry);
            char label[256];from_game(entry.str,label,sizeof(label));
            if(pause && row==0) SDL_strlcpy(label,menu_text(34),sizeof(label));
            bool hidden=true;
            tig_button_is_hidden(info->buttons[index].button_handle,&hidden);
            bool saving=info->buttons[index].field_10==MM_WINDOW_SAVE_GAME;
            menu_button((SDL_FRect){x+55,first+row*81,w-110,58},500+index,label,!hidden && !(saving && modern_tutorial_active()));
        }
        if(type!=MM_WINDOW_MAINMENU) centered(0,menu_text(pause?34:4003),canvas_w/2,y+h-46,MUTED);
        return;
    }
    ModernGraphics* g=&modern_graphics;
    bool pending=g->deadline!=0;
    float ox=x+64,ow=w-128;
    const int actions[]={407,406,408,409,418};
    const char* tabs[]={tr("Graphismes","Graphics"),menu_text(4000),menu_text(4001),menu_text(4002),tr("Raccourcis","Key bindings")};
    float tab_width=(ow-24)/5;
    for(int i=0;i<5;i++){
        SDL_FRect tab={ox+i*(tab_width+6),y+83,tab_width,44};
        bool active=options_tab==i-1;
        option_button(tab,actions[i],tabs[i],active,!pending);
        if(active)rule(tab.x+6,tab.y+tab.h-2,tab.w-12,GOLD);
    }
    if(options_tab==3)draw_key_options(ox,y,ow);
    else if(options_tab>=0){
        const char* sections[]={tr("Règles de jeu","Game rules"),tr("Image et messages","Visual effects and messages"),tr("Volume","Volume")};
        option_section(ox,y+151,ow,sections[options_tab]);
        float row=y+193;
        for(int i=0;i<8;i++){
            ModernOption option;
            if(!modern_options_state(i,&option))continue;
            char value[256],label[256];
            SDL_strlcpy(label,game_text(option.label),sizeof(label));
            if(option.text)SDL_strlcpy(value,game_text(option.text),sizeof(value));
            else snprintf(value,sizeof(value),"%d / %d",option.value,option.maximum);
            option_choice(ox,row,ow,label,value,430+i*2,431+i*2,
                option.enabled && (!option.numeric || option.value>0),
                option.enabled && (!option.numeric || option.value<option.maximum),option.enabled);
            if(option.numeric && option.maximum>0){
                float label_width=option_label_width(ow);
                float bx=ox+label_width+50,bw=fminf(355,ow-label_width)-100;
                fill((SDL_FRect){bx,row+39,bw,3},(SDL_Color){76,57,37,255});
                fill((SDL_FRect){bx,row+39,bw*option.value/option.maximum,3},GOLD);
            }
            row+=options_tab==0?43:62;
        }
        if(options_tab==0){
            bool autosave=settings_get_value(&settings,MODERN_AUTOSAVE_KEY)!=0;
            MesFileEntry entry={.num=autosave?1:0};
            const char* value=autosave?tr("Oui","Yes"):tr("Non","No");
            if(option_boolean_file!=MES_FILE_HANDLE_INVALID && mes_search(option_boolean_file,&entry))value=game_text(entry.str);
            option_row(ox,row,ow,tr("Sauvegardes automatiques","Automatic saves"),true);
            option_button((SDL_FRect){ox+option_label_width(ow),row+3,155,36},447,value,false,true);
            float hx=ox+option_label_width(ow)+172;
            button_label(0,tr("Avant et après les combats, et avant les changements de zone.",
                "Before and after combat, and before changing areas."),(SDL_FRect){hx,row,ox+ow-hx,42},false,MUTED);
            row+=43;
            option_row(ox,row,ow,tr("Dossier des sauvegardes","Save directory"),true);
            option_button((SDL_FRect){ox+option_label_width(ow),row+3,155,36},448,tr("Modifier…","Change…"),false,!tig_net_is_active());
            button_label(0,*modern_save_directory_get()?tr("Personnalisé","Custom"):tr("Dossier du jeu","Game folder"),
                (SDL_FRect){hx,row,ox+ow-hx,42},false,MUTED);
            row+=43;
            option_section(ox,row+6,ow,tr("Compagnons","Companions"));
            row+=44;
            for(int i=0;i<2;i++){
                bool on=settings_get_value(&settings,i?MODERN_FOLLOWER_AUTO_PICKUP_KEY:MODERN_UNLIMITED_FOLLOWERS_KEY)!=0;
                MesFileEntry entry={.num=on?1:0};
                const char* value=on?tr("Oui","Yes"):tr("Non","No");
                if(option_boolean_file!=MES_FILE_HANDLE_INVALID && mes_search(option_boolean_file,&entry))value=game_text(entry.str);
                option_row(ox,row,ow,i?tr("Ramassage automatique","Automatic pickup"):tr("Compagnons illimités","Unlimited companions"),true);
                option_button((SDL_FRect){ox+option_label_width(ow),row+3,155,36},i?419:417,value,false,!tig_net_is_active());
                const char* help=i?tr("Les compagnons ramassent les objets au sol. Oui par défaut dans le jeu original.","Companions collect items from the ground. Yes is the original game’s default."):
                    tr("Ignore la limite de Charisme du groupe.","Ignores the party’s Charisma limit.");
                float hx=ox+option_label_width(ow)+172;
                button_label(0,help,(SDL_FRect){hx,row,ox+ow-hx,42},false,MUTED);
                row+=43;
            }
        }
    } else {
        option_section(ox,y+151,ow,tr("Affichage","Display"));
        const char* modes[]={tr("Fenêtre","Windowed"),tr("Plein écran sans bordure","Borderless fullscreen"),tr("Plein écran exclusif","Exclusive fullscreen")};
        option_choice(ox,y+197,ow,tr("Mode d’affichage","Display mode"),modes[g->selected.mode],410,411,!pending,!pending,!pending);
        char resolution[64];snprintf(resolution,sizeof(resolution),"%d × %d",g->selected.width,g->selected.height);
        bool resize=!pending && g->count>1 && g->selected.mode!=1;
        option_choice(ox,y+250,ow,tr("Résolution","Resolution"),resolution,412,413,resize,resize,resize);
        if(g->selected.mode==1)text_draw(0,tr("Le plein écran sans bordure utilise la résolution du bureau.","Borderless fullscreen uses the desktop resolution."),ox,y+305,MUTED);

        option_row(ox,y+331,ow,tr("Cartes HD","HD maps"),true);
        option_button((SDL_FRect){ox+option_label_width(ow),y+334,ow-option_label_width(ow),36},446,
            tr("Lancer la génération…","Start generation…"),false,!pending);
        option_section(ox,y+399,ow,tr("Déplacements","Movement"));
        option_row(ox,y+443,ow,tr("Mode de caméra","Camera mode"),true);
        option_button((SDL_FRect){ox+option_label_width(ow),y+446,206,36},429,follow_camera?tr("Vue suivie","Follow Camera"):tr("Libre","Free"),false,!pending);
        text_draw(0,follow_camera?tr("Les touches de direction configurées déplacent le personnage.","Your movement keys move the character."):
            tr("Les touches de direction configurées déplacent la caméra.","Your movement keys pan the camera."),ox,y+491,MUTED);
        option_section(ox,y+527,ow,tr("Lisibilité","Readability"));
        char scale[32];snprintf(scale,sizeof(scale),"%d %%",text_scale);
        option_choice(ox,y+571,ow,tr("Taille du texte","Text size"),scale,426,427,!pending && text_scale>75,!pending && text_scale<150,true);
        button_label(MENU_BUTTON_FONT,tr("Aperçu du texte","Text preview"),(SDL_FRect){ox,y+627,option_label_width(ow)-12,42},false,GOLD);
        option_button((SDL_FRect){ox+option_label_width(ow),y+630,206,36},428,tr("Par défaut","Defaults"),false,!pending && text_scale!=100);
    }
    rule(ox,y+h-116,ow,(SDL_Color){151,114,65,210});
    if(pending){
        Uint64 now=SDL_GetTicks();
        char question[180];snprintf(question,sizeof(question),tr("Conserver cet affichage ? Rétablissement dans %d s.","Keep these display settings? Reverting in %d s."),
            g->deadline>now?(int)((g->deadline-now+999)/1000):0);
        text_draw(1,question,ox,y+h-104,GOLD);
        option_button((SDL_FRect){ox,y+h-68,160,44},416,tr("Rétablir","Revert"),false,true);
        option_button((SDL_FRect){ox+ow-160,y+h-68,160,44},415,tr("Conserver","Keep"),false,true);
    }else{
        option_button((SDL_FRect){ox,y+h-72,144,44},405,menu_text(4003),false,true);
        if(options_tab<0){
            if(*g->status)button_label(0,g->status,(SDL_FRect){ox+156,y+h-108,ow-312,36},true,GOLD);
            option_button((SDL_FRect){ox+ow-224,y+h-72,224,44},414,tr("Appliquer l’affichage","Apply display settings"),false,g->count>0);
        }
    }
}

static void menu_name_focus(bool focus)
{
    name_focused=focus;name_replace=focus;
    if(focus)SDL_StartTextInput(window);else SDL_StopTextInput(window);
}

#include "modern_name_input.inc"

static bool creation_menu_action(int action)
{
    MainMenuWindowType type=mainmenu_ui_window_type_get();
    if(portrait_editor_action(action))return true;
    if(background_editor) return background_editor_action(action);
    if(action==588 && type==MM_WINDOW_NEW_CHAR) {
        ModernCharacter c;
        if(modern_mainmenu_character(&c,2) && c.editable) {menu_name_focus(false);background_editor_open(c.object);}
        return true;
    }
    if(action!=522 && name_focused)menu_name_focus(false);
    if(action>=500 && action<=510) {
        if(name_focused)menu_name_focus(false);
        description_scroll=0;
        if(type==MM_WINDOW_NEW_CHAR) {
            if(action==504 || action==505)description_tab=1;
            if(action==506 || action==507)description_tab=2;
        }
        if(type==MM_WINDOW_LOAD_GAME || type==MM_WINDOW_SAVE_GAME)thumbnail_index=-2;
        modern_mainmenu_activate(action-500);button_count=0;return true;
    }
    if(action==522) {
        if(type==MM_WINDOW_NEW_CHAR || (type==MM_WINDOW_SAVE_GAME && sub_5496C0(type)->selected_index==0))menu_name_focus(!name_focused);
        return true;
    }
    if(action==520 || action==521) {
        modern_mainmenu_gender(action==520?-1:1);description_tab=0;description_scroll=0;return true;
    }
    if(action>=530 && action<=532) {description_tab=action-530;description_scroll=0;return true;}
    if(action==533 || action==534) {derived_stats=action==534;return true;}
    if(action==540 || action==541) {
        description_scroll+=action==540?-3:3;
        if(description_scroll<0)description_scroll=0;
        if(description_scroll>description_max)description_scroll=description_max;
        return true;
    }
    if(type==MM_WINDOW_LOAD_GAME || type==MM_WINDOW_SAVE_GAME) {
        if(action>=550 && action<558) {modern_mainmenu_save_select(save_page*8+action-550);thumbnail_index=-2;
            if(type==MM_WINDOW_SAVE_GAME && sub_5496C0(type)->selected_index==0)menu_name_focus(true);return true;}
        if(action==560 || action==561) {
            int pages=(sub_5496C0(type)->cnt+7)/8;
            save_page+=action==560?-1:1;
            if(save_page<0)save_page=0;if(save_page>=pages)save_page=pages>0?pages-1:0;
            return true;
        }
    }
    if(type==MM_WINDOW_CHAREDIT || play_sheet()) {
        if(action>=651 && action<=654) {
            sheet_category=action-650;sheet_page=sheet_selected=0;
            if(sheet_category==4)sheet_scheme_focus();else sheet_select_detail(sheet_category,0);return true;
        }
        if(sheet_category==4 && (action==655 || action==656)) {
            int pages=(modern_charedit_scheme_count()+7)/8;
            sheet_scheme_page+=action==655?-1:1;
            if(sheet_scheme_page<0)sheet_scheme_page=0;
            if(sheet_scheme_page>=pages)sheet_scheme_page=pages>0?pages-1:0;
            return true;
        }
        if(sheet_category==4 && action>=660 && action<668) {
            modern_charedit_scheme_select(sheet_scheme_page*8+action-660);return true;
        }
        if(action>=684 && action<=687) {
            sheet_page=action-684;sheet_selected=sheet_page*4;sheet_select_detail(1,sheet_selected);return true;
        }
        if(action>=690 && action<700) {sheet_select_detail(0,action-690);return true;}
        if(action>=620 && action<640) {
            int index=(action-620)/2;sheet_select_detail(0,index);message_text[0]=0;
            modern_charedit_adjust(0,index,action%2?1:-1);return true;
        }
        if(action>=660 && action<676) {
            sheet_selected=sheet_category==1?sheet_page*4+action-660:action-660;
            sheet_select_detail(sheet_category,sheet_selected);return true;
        }
        if(action>=676 && action<=682) {
            sheet_select_detail(sheet_category,sheet_selected);sheet_degree=action-676;return true;
        }
        if(action==640 || action==641) {
            sheet_select_detail(sheet_category,sheet_selected);message_text[0]=0;
            modern_charedit_adjust(sheet_category,sheet_selected,action==641?1:-1);return true;
        }
        if(action>=600 && action<608) {
            sheet_selected=sheet_page*4+(action-600)/2;
            sheet_select_detail(1,sheet_selected);message_text[0]=0;
            modern_charedit_adjust(1,sheet_selected,action%2?1:-1);return true;
        }
    }
    return false;
}

/* Zoom affects the world raster only; native fonts and controls retain their density. */
static bool hud_region(float x,float y);
static int zoom_base_width,zoom_base_height;
static float world_zoom=1,zoom_anchor_x=.5f,zoom_anchor_y=.5f;
static bool zoom_pending;
static bool world_zoom_allowed(void)
{
    int panel=native_panel(),mode=intgame_mode_get();
    return enabled && in_game && visible() && !mainmenu_ui_is_active() && !journal
        && (panel==0 || panel==5) && !intgame_is_compact_interface()
        && (mode==INTGAME_MODE_MAIN || mode==INTGAME_MODE_SPELL
            || mode==INTGAME_MODE_SKILL || mode==INTGAME_MODE_ITEM);
}
bool modern_follow_camera_active(void)
{
    return (follow_camera || (gamepad.enabled && gamepad.active)) && world_zoom_allowed() && !menu_suspended
        && !slide_ui_is_active() && !tactical_active();
}

/* The selection accessor also rejects companions that can no longer be controlled. */
static int64_t follow_control_actor(void)
{
    int64_t selected=modern_party_selected();
    return selected ? selected : player_get_local_pc_obj();
}

#include "modern_free_camera.inc"

typedef struct CameraAxis {
    double fraction;
    double velocity;
} CameraAxis;

typedef struct CameraMotion {
    Uint64 sample_time;
    int64_t x, y;
    double from_x, from_y, duration;
} CameraMotion;

static void follow_camera_target(CameraMotion* motion, Uint64 now, int64_t x, int64_t y,
    double* target_x, double* target_y)
{
    double elapsed=(now-motion->sample_time)*1e-9;
    if (!motion->sample_time || llabs(x-motion->x)>48 || llabs(y-motion->y)>48) {
        *motion=(CameraMotion){now,x,y,(double)x,(double)y,0};
    }
    double phase=motion->duration>0 ? fmin(1.0,elapsed/motion->duration) : 1.0;
    *target_x=motion->from_x+(motion->x-motion->from_x)*phase;
    *target_y=motion->from_y+(motion->y-motion->from_y)*phase;
    if (x==motion->x && y==motion->y) return;

    // Spread a confirmed animation step over one pose interval. Start where
    // the previous segment actually reached, even if this pose arrived early.
    double interval=fmin(0.12,fmax(0.025,elapsed));
    double duration=motion->duration>0 && elapsed<0.2 ? (motion->duration+interval)*0.5 : interval;
    *motion=(CameraMotion){now,x,y,*target_x,*target_y,duration};
}

static const double follow_camera_frequency=52.0;

static int64_t follow_camera_step(CameraAxis* axis, double distance, double seconds, double decay)
{
    // Exact critically damped motion. A new animation pose changes the target
    // without abruptly changing camera velocity between rendered frames.
    const double frequency=follow_camera_frequency;
    double error=distance-axis->fraction;
    double slope=axis->velocity-frequency*error;
    double next=distance+(-error+slope*seconds)*decay;
    axis->velocity=(axis->velocity-frequency*slope*seconds)*decay;
    int64_t pixels=llround(next);
    axis->fraction=next-pixels;
    return pixels;
}

void modern_follow_camera_tick(void)
{
    static Uint64 last;
    static CameraAxis horizontal, vertical;
    static CameraMotion motion;
    if (!modern_follow_camera_active()) {
        last=0;
        motion=(CameraMotion){0};
        horizontal=(CameraAxis){0};
        vertical=(CameraAxis){0};
        return;
    }
    int64_t pc=follow_control_actor();
    if (!pc)return;
    int64_t dx,dy;
    location_calc_dist_from_screen_center(obj_field_int64_get(pc,OBJ_F_LOCATION),&dx,&dy);
    dx-=obj_field_int32_get(pc,OBJ_F_OFFSET_X);
    dy-=obj_field_int32_get(pc,OBJ_F_OFFSET_Y);

    Uint64 now=SDL_GetTicksNS();
    double seconds=last ? (now-last)*1e-9 : 1.0/60.0;
    last=now;
    int64_t origin_x,origin_y;
    location_origin_get(&origin_x,&origin_y);
    double target_x,target_y;
    /* Sample the actor in a viewport-independent frame. A zoom changes the
     * screen centre, not the actor's motion; feeding that change to the spring
     * caused a sideways drift while the framebuffer was resized. */
    int64_t center_x=hrp_iso_window_width_get()/2,center_y=hrp_iso_window_height_get()/2;
    static int previous_width,previous_height;
    static Uint64 zoom_log_time;
    if(previous_width!=hrp_iso_window_width_get() || previous_height!=hrp_iso_window_height_get()) {
        previous_width=hrp_iso_window_width_get();previous_height=hrp_iso_window_height_get();
        if(gamepad.active && SDL_GetTicks()-zoom_log_time>=250) {
            zoom_log_time=SDL_GetTicks();modern_pad_log("zoom-follow-error",(int)dx,(int)dy);
        }
    }
    follow_camera_target(&motion,now,dx+origin_x-center_x,dy+origin_y-center_y,&target_x,&target_y);
    double decay=exp(-follow_camera_frequency*seconds);
    int64_t step_x=follow_camera_step(&horizontal,target_x+center_x-origin_x,seconds,decay);
    int64_t step_y=follow_camera_step(&vertical,target_y+center_y-origin_y,seconds,decay);
    if (step_x || step_y) {
        if (llabs(step_x)<hrp_iso_window_width_get() && llabs(step_y)<hrp_iso_window_height_get()) {
            scroll_by(step_x,step_y);
        } else {
            location_origin_scroll(step_x,step_y);
            iso_invalidate_rect(NULL);
        }
    }
}

static void world_zoom_sync(void)
{
    int output_width,output_height;
    if(!window || !SDL_GetWindowSize(window,&output_width,&output_height)
        || output_width<=0 || output_height<=0)return;
    /* Match the usable window, including fullscreen areas reserved by macOS. */
    float scale=fmaxf(1,fmaxf(800.0f/output_width,600.0f/output_height));
    scale=fminf(scale,fminf(4096.0f/output_width,4096.0f/output_height));
    zoom_base_width=(int)lroundf(output_width*scale);
    zoom_base_height=(int)lroundf(output_height*scale);
    float minimum=fmaxf(.5f,fmaxf(zoom_base_width/4096.0f,zoom_base_height/4096.0f));
    float maximum=fminf(zoom_base_width/800.0f,zoom_base_height/600.0f);
    world_zoom=fmaxf(minimum,fminf(maximum,world_zoom));
    /* A modal blocks camera input, not its scale. Resetting here exposed a
     * 100% world frame when a panel closed before the next UI tick. Keep the
     * same raster throughout modern panels, dialogue and pause menus. */
    bool active=enabled && in_game && !intgame_is_compact_interface();
    float zoom=active?world_zoom:1;
    int width=(int)lroundf(zoom_base_width/zoom),height=(int)lroundf(zoom_base_height/zoom);
    if(width==hrp_iso_window_width_get() && height==hrp_iso_window_height_get()) {zoom_pending=false;return;}
    float ax=active && zoom_pending?zoom_anchor_x:.5f,ay=active && zoom_pending?zoom_anchor_y:.5f;
    if(!modern_world_resize(width,height,ax,ay)) {
        world_zoom=(float)zoom_base_width/hrp_iso_window_width_get();
        SDL_Log("World zoom: unable to resize framebuffer");
    }
    zoom_pending=false;
}
static bool world_zoom_event(SDL_Event* event)
{
    if(event->type!=SDL_EVENT_MOUSE_WHEEL || !world_zoom_allowed() || native_panel())return false;
    int w,h;SDL_GetWindowSize(window,&w,&h);if(w<=0 || h<=0)return false;
    float x=event->wheel.mouse_x/w,y=event->wheel.mouse_y/h;
    if(hud_region(x*canvas_w,y*canvas_h))return true;
    if(SDL_GetMouseState(NULL,NULL)&(SDL_BUTTON_LMASK|SDL_BUTTON_RMASK|SDL_BUTTON_MMASK))return true;
    float rx,ry;
    if(!SDL_RenderCoordinatesFromWindow(renderer,event->wheel.mouse_x,event->wheel.mouse_y,&rx,&ry))return true;
    x=rx/hrp_iso_window_width_get();y=ry/hrp_iso_window_height_get();
    if(x<0 || x>1 || y<0 || y>1)return true;
    float delta=event->wheel.y;
    if(event->wheel.direction==SDL_MOUSEWHEEL_FLIPPED)delta=-delta;
    float minimum=fmaxf(.5f,fmaxf(zoom_base_width/4096.0f,zoom_base_height/4096.0f));
    float maximum=fminf(zoom_base_width/800.0f,zoom_base_height/600.0f);
    world_zoom=fmaxf(minimum,fminf(maximum,world_zoom*powf(1.12f,fmaxf(-8,fminf(8,delta)))));
    zoom_anchor_x=fmaxf(0,fminf(1,x));zoom_anchor_y=fmaxf(0,fminf(1,y));zoom_pending=true;
    return true;
}


void modern_ui_menu_tick(void)
{
    world_zoom_sync();
    save_directory_tick();
    pad_ui_tick();
    if (!enabled) return;
    if(save_directory_open) {
        if(pending_action>=0){int action=pending_action;pending_action=-1;save_directory_action(action);}
        return;
    }
    if(mainmenu_ui_is_active() && mainmenu_ui_window_type_get()==MM_WINDOW_SHOP) {
        in_game=true;panels_tick();
        if(pending_action>=0) {int action=pending_action;pending_action=-1;panels_action(action);}
        return;
    }
    int type=mainmenu_ui_is_active() ? (int)mainmenu_ui_window_type_get() : -1;
    if (type != menu_previous_type) {
        modern_graphics_cancel();
        if(background_editor) {background_editor=false;background_text_field=0;SDL_StopTextInput(window);}
        if(name_focused)menu_name_focus(false);
        description_scroll=0;description_tab=2;derived_stats=false;
        sheet_category=1;sheet_page=sheet_selected=0;sheet_select_detail(1,0);message_text[0]=0;
        thumbnail_index=-2;
        if(type==MM_WINDOW_LOAD_GAME || type==MM_WINDOW_SAVE_GAME) {
            int selected=sub_5496C0(type)->selected_index;
            if(type==MM_WINDOW_SAVE_GAME) {
                if(selected<0)selected=0;
                modern_mainmenu_save_select(selected);
                if(selected==0)menu_name_focus(true);
            }
            save_page=selected>=0?selected/8:0;
        }
        options_tab=-1;key_edit=-1;
        if (type==MM_WINDOW_OPTIONS) modern_graphics_begin();
        menu_previous_type=type;
        menu_hovered_action=-1;
        button_count=0;
        pressed_action=-1;click_captured=false;
    }
    modern_graphics_tick();
    if (native_menu() && !confirming_menu && tutorial_menu_tick(type)) return;
    if (!native_menu() || pending_action<400 || pending_action>699) return;
    int action=pending_action;pending_action=-1;
    if(type==MM_WINDOW_OPTIONS && action==448) {
        save_directory_open=true;save_directory_phase=0;button_count=0;
        pressed_action=-1;click_captured=false;modern_pad_barrier(&gamepad);return;
    }
    if(type==MM_WINDOW_OPTIONS && action>=430 && action<446) {
        if(options_tab>=0 && !modern_graphics.deadline)modern_options_adjust((action-430)/2,action%2?1:-1);
        return;
    }
    if(type==MM_WINDOW_OPTIONS && key_options_action(action))return;
    if(creation_menu_action(action))return;
    bool locked=type==MM_WINDOW_MAINMENU_IN_PLAY_LOCKED;
    menu_suspended=true; /* Classic confirmation dialogs must remain interactive. */
    switch (action) {
    case 400: modern_mainmenu_activate(locked?2:4); break;
    case 401: if(!locked) modern_mainmenu_activate(0); break;
    case 402: if(!locked) modern_mainmenu_activate(1); break;
    case 403: modern_mainmenu_activate(locked?0:2); break;
    case 404: modern_mainmenu_activate(locked?1:3); break;
    case 405: if(type==MM_WINDOW_OPTIONS)modern_options_return();else mainmenu_ui_close(true); break;
    case 406: if(!modern_graphics.deadline && modern_options_select(0))options_tab=0;break;
    case 407: if(!modern_graphics.deadline)options_tab=-1;break;
    case 408: if(!modern_graphics.deadline && modern_options_select(1))options_tab=1;break;
    case 409: if(!modern_graphics.deadline && modern_options_select(2))options_tab=2;break;
    case 446:
        if(type==MM_WINDOW_OPTIONS && !modern_graphics.deadline) {
            char* executable=modern_maps_executable(NULL);
            bool proceed=prepare_maps(executable,true);
            SDL_free(executable);
            pressed_action=-1;click_captured=false;button_count=0;
            if(!proceed){SDL_Event quit={0};quit.type=SDL_EVENT_QUIT;SDL_PushEvent(&quit);}
        }
        break;
    case 410: modern_graphics_mode(-1); break;
    case 411: modern_graphics_mode(1); break;
    case 412: modern_graphics_resolution(-1); break;
    case 413: modern_graphics_resolution(1); break;
    case 414: modern_graphics_apply(); break;
    case 415: modern_graphics_confirm(); break;
    case 416: modern_graphics_cancel(); break;
    case 429:
        if(type==MM_WINDOW_OPTIONS && options_tab<0 && !modern_graphics.deadline) {
            follow_camera=!follow_camera;
            save_settings();
        }
        break;
    case 426:case 427:case 428:
        if(type==MM_WINDOW_OPTIONS && options_tab<0 && !modern_graphics.deadline) {
            text_scale=action==428?100:text_scale+(action==426?-25:25);
            if(text_scale<75)text_scale=75;
            if(text_scale>150)text_scale=150;
            save_settings();
        }
        break;
    case 447:
        if(type==MM_WINDOW_OPTIONS && options_tab==0) {
            settings_set_value(&settings,MODERN_AUTOSAVE_KEY,!settings_get_value(&settings,MODERN_AUTOSAVE_KEY));
            settings_save(&settings);
        }
        break;
    case 419:
        if(type==MM_WINDOW_OPTIONS && options_tab==0 && !tig_net_is_active()) {
            settings_set_value(&settings,MODERN_FOLLOWER_AUTO_PICKUP_KEY,!settings_get_value(&settings,MODERN_FOLLOWER_AUTO_PICKUP_KEY));
            settings_save(&settings);
        }
        break;
    case 417:
        if(type==MM_WINDOW_OPTIONS && options_tab==0 && !tig_net_is_active()) {
            settings_set_value(&settings,MODERN_UNLIMITED_FOLLOWERS_KEY,settings_get_value(&settings,MODERN_UNLIMITED_FOLLOWERS_KEY)==1?0:1);
            settings_save(&settings);
        }
        break;
    }
    menu_suspended=false;
    button_count=0;
}

/* Native play panels share this file's text, materials and input helpers. */
#include "modern_map_cache.inc"
#include "modern_panels.inc"
#include "modern_floating_health.inc"
#include "modern_combat.inc"
#include "modern_party.inc"
#include "modern_gamepad_ui.inc"
#include "modern_save_directory_ui.inc"

/* Stable-size maintenance controls for the character currently controlled. */
static int maintained_ids[32],maintained_spells[32],maintained_count,maintained_page;
static int64_t maintained_actor,maintained_pressed_actor;
static int maintained_pressed_id=-1;
static SDL_FRect maintained_rect;

static bool maintained_region(float x,float y)
{
    return hud && !journal && !native_panel() && maintained_rect.w>0 && inside(maintained_rect,x,y);
}

static void draw_maintained_spells(void)
{
    maintained_rect=(SDL_FRect){0};
    if(!hud || journal || native_panel())return;
    int64_t actor=combat_input_actor();
    /* Keep the player's effects visible during enemy turns, without commands. */
    if(!actor)actor=player_get_local_pc_obj();
    if(!actor || !obj_handle_is_valid(actor))return;
    if(actor!=maintained_actor){maintained_page=0;maintained_actor=actor;}
    maintained_count=modern_maintained_spells(actor,maintained_ids,maintained_spells,32);
    int capacity=stat_level_get(actor,STAT_INTELLIGENCE)/4;
    if(capacity<0)capacity=0;if(capacity>5)capacity=5;
    int slots=maintained_count>capacity?maintained_count:capacity;
    bool integrated=!tactical_active();
    int page_size=integrated?3:5;
    if(integrated && slots<3)slots=3;
    if(!slots)return;
    int pages=(slots+page_size-1)/page_size;if(maintained_page>=pages)maintained_page=pages-1;
    int visible=slots-maintained_page*page_size;if(visible>page_size)visible=page_size;
    float width=190+visible*46+(pages>1?62:0),x=(canvas_w-width)/2,y=82;
    maintained_rect=integrated?top_bar_rect(535,10,340,72):(SDL_FRect){x,y,width,64};
    if(!integrated) {
        hud_panel(maintained_rect);
        text_compact(tactical_text(TC_MAINTAINED),x+14,y+12,150,false,GOLD);
        char count[40];snprintf(count,sizeof(count),"%d / %d",maintained_count,capacity);
        text_draw(0,count,x+14,y+36,MUTED);
    }
    bool ready=combat_input_ready(actor) && intgame_mode_get()!=INTGAME_MODE_DIALOG;
    int hovered=-1;SDL_FRect hover={0};
    for(int i=0;i<visible;i++) {
        int index=maintained_page*page_size+i;bool active=index<maintained_count;
        SDL_FRect r=integrated?top_bar_spell_rect(i):(SDL_FRect){x+174+i*46,y+10,40,44};
        if(integrated && top_bar_texture)top_bar_control(r,2500+i,active && ready);
        else button(r,2500+i,"",-1,active,active && ready);
        if(active) {
            draw_art(spell_icon(maintained_spells[index]),(SDL_FRect){r.x+4,r.y+4,r.w-8,r.h-8},true);
            if(inside(r,mouse_x,mouse_y)){hovered=index;hover=r;}
        }
    }
    if(pages>1) {
        button(integrated?top_bar_rect(780,29,38,38):(SDL_FRect){x+width-70,y+18,26,28},2505,"<",-1,false,maintained_page>0);
        button(integrated?top_bar_rect(830,29,38,38):(SDL_FRect){x+width-40,y+18,26,28},2506,">",-1,false,maintained_page+1<pages);
    }
    if(hovered>=0) {
        if(integrated)y=10;
        char name[2048];SDL_strlcpy(name,game_text(spell_name(maintained_spells[hovered])),sizeof(name));
        float w=fminf(540,fmaxf(260,text_measure(1,name)+24)),xx=fmaxf(8,fminf(canvas_w-w-8,hover.x));
        SDL_FRect content={xx+14,y+86,w-28,0};int lines=menu_paragraph(name,content,0,GOLD);
        if(lines>3)lines=3;
        float h=lines*text_line_height()+50;
        hud_panel((SDL_FRect){xx,y+74,w,h});
        content.h=lines*text_line_height();menu_paragraph(name,content,0,GOLD);
        text_compact(ready?tr("Cliquer pour arrêter le sort","Click to stop the spell"):tactical_text(actor==combat_input_actor()?TC_BUSY:TC_WAIT),xx+14,y+94+lines*text_line_height(),w-28,false,MUTED);
    }
}

static bool maintained_action(int action)
{
    if(action<2500 || action>2506)return false;
    if(!hud || journal || native_panel() || mainmenu_ui_is_active())return true;
    if(action>=2505){maintained_page+=action==2505?-1:1;if(maintained_page<0)maintained_page=0;return true;}
    /* The slot can change while the mouse is held: act on the pressed run ID. */
    if(maintained_pressed_id>=0 && maintained_pressed_actor==combat_input_actor()
        && intgame_mode_get()!=INTGAME_MODE_DIALOG)
        modern_spell_stop(maintained_pressed_actor,maintained_pressed_id);
    maintained_pressed_id=-1;
    return true;
}

static SDL_FRect quest_tracker_rect(void)
{
    return (SDL_FRect){canvas_w-335,85,320,116};
}

static void draw_quest_tracker(void)
{
    if(journal || native_panel() || tactical_active() || !hud)return;
    notebook_sync();if(tracked_quest<0)return;
    if(!tracked_refresh || SDL_GetTicks()-tracked_refresh>2000){
        tracked_refresh=SDL_GetTicks();tracked_text[0]=0;
        int64_t pc=player_get_local_pc_obj();QuestLogbookEntry quests[2000];
        int count=quest_get_logbook_data(pc,quests);
        for(int i=0;i<count;i++)if(quests[i].num==tracked_quest){
            if(quests[i].state==QUEST_STATE_ACCEPTED || quests[i].state==QUEST_STATE_ACHIEVED){
                char raw[32768];quest_copy_description(pc,tracked_quest,raw,sizeof(raw));
                from_game(raw,tracked_text,sizeof(tracked_text));
            }
            break;
        }
    }
    if(!*tracked_text)return;
    SDL_FRect r=quest_tracker_rect();
    hud_panel(r);
    if(inside(r,mouse_x,mouse_y))outline((SDL_FRect){r.x+5,r.y+5,r.w-10,r.h-10},UI_RED_BORDER);
    text_draw(0,tr("Quête suivie","Tracked quest"),r.x+14,r.y+13,menu_control_color(r,false,true));
    rule(r.x+14,r.y+35,r.w-28,MUTED);
    menu_paragraph(tracked_text,(SDL_FRect){r.x+14,r.y+45,r.w-28,54},0,GOLD);
    if(button_count<MAX_BUTTONS)buttons[button_count++]=(Button){r,2301,true};
}


static bool hud_region(float x,float y)
{
    if(tactical_log_region(x,y))return true;
    if(maintained_region(x,y) || party_region(x,y))return true;
    if(!tactical_active() && tracked_quest>=0 && *tracked_text && inside(quest_tracker_rect(),x,y))return true;
    if(tactical_active())return tactical_region(x,y);
    return inside(top_bar_rect(0,0,TOP_BAR_SOURCE_WIDTH,TOP_BAR_SOURCE_HEIGHT),x,y)
        || inside(bottom_bar_rect(0,0,BOTTOM_BAR_SOURCE_WIDTH,BOTTOM_BAR_SOURCE_HEIGHT),x,y);
}

#include "modern_tutorial_lessons.inc"

static int hit(float x,float y)
{
    for(int i=button_count-1;i>=0;i--) if(buttons[i].enabled && inside(buttons[i].rect,x,y)) return buttons[i].action;
    return -1;
}

static void quickslot_hint(int slot,char* hint,size_t capacity)
{
    hint[0]=0;
    if(slot<0 || slot>=20)return;
    Hotkey* hk=modern_hotkey_get(slot);
    if(!hk || hk->type==HOTKEY_NONE)return;
    char name[2048]="";
    if(hk->type==HOTKEY_ITEM || hk->type==HOTKEY_ITEM_SPELL) {
        int64_t item=hk->item_obj.obj;
        if(!item || !obj_handle_is_valid(item))return;
        /* Examine preserves identification rules and the installed translation. */
        object_examine(item,combat_input_actor(),name);
    } else if(hk->type==HOTKEY_SPELL && hk->data>=0 && hk->data<SPELL_COUNT)
        SDL_strlcpy(name,spell_name(hk->data),sizeof(name));
    else if(hk->type==HOTKEY_SKILL && hk->data>=0 && hk->data<4)
        SDL_strlcpy(name,sub_57A700(hk->data),sizeof(name));
    if(!*name)return;
    snprintf(hint,capacity,"[%s%d] %s",slot>=10?tr("Maj + ","Shift + "):"",(slot+1)%10,game_text(name));
    if(hk->type==HOTKEY_ITEM_SPELL && hk->data>=0 && hk->data<SPELL_COUNT) {
        SDL_strlcat(hint," · ",capacity);
        SDL_strlcat(hint,game_text(spell_name(hk->data)),capacity);
    }
}

static void draw_quickslot_hint(void)
{
    SDL_FRect anchor={0};int slot=-1;
    if(native_panel()) {
        slot=binding_slot_at(mouse_x,mouse_y);
        if(slot>=0)anchor=binding_slots[slot%10];
    } else if(hud) {
        for(int i=button_count-1;i>=0;i--)if(inside(buttons[i].rect,mouse_x,mouse_y)) {
            if(buttons[i].action>=300 && buttons[i].action<320){slot=buttons[i].action-300;anchor=buttons[i].rect;}
            break;
        }
    }
    char hint[4096];quickslot_hint(slot,hint,sizeof(hint));if(!*hint)return;
    float width=fminf(fminf(540,canvas_w-24),fmaxf(150,text_measure(1,hint)+28));
    float xx=fmaxf(12,fminf(canvas_w-width-12,anchor.x+anchor.w/2-width/2));
    SDL_FRect content={xx+14,0,width-28,0};
    int lines=menu_paragraph(hint,content,0,GOLD);if(lines>4)lines=4;
    float height=lines*text_line_height()+18,yy=fmaxf(8,anchor.y-height-8);
    SDL_FRect box={xx,yy,width,height};hud_panel(box);
    content.y=yy+9;content.h=height-18;menu_paragraph(hint,content,0,GOLD);
}

static void render_overlay(SDL_Renderer* target)
{
    if(slide_ui_is_active() || tig_movie_is_playing())return;
    bool menu=native_menu();
    if(!menu && !native_panel() && (!visible() || (!hud && !journal))) return;
    renderer=target;
    if(journal && !capturing && !captured && SDL_getenv("ARCANUM_UI_CAPTURE_DIR")) capture_reviews();
    update_geometry();
    int ww,wh;
    SDL_GetWindowSize(window,&ww,&wh);
    float mx,my;SDL_GetMouseState(&mx,&my);
    if(!gamepad.active && ww>0 && wh>0) {mouse_x=mx*canvas_w/ww;mouse_y=my*canvas_h/wh;}
    int old_w,old_h;SDL_RendererLogicalPresentation old_mode;
    SDL_GetRenderLogicalPresentation(renderer,&old_w,&old_h,&old_mode);
    SDL_SetRenderLogicalPresentation(renderer,(int)canvas_w,(int)canvas_h,SDL_LOGICAL_PRESENTATION_LETTERBOX);
    SDL_BlendMode old_blend;SDL_GetRenderDrawBlendMode(renderer,&old_blend);
    SDL_SetRenderDrawBlendMode(renderer,SDL_BLENDMODE_BLEND);
    button_count=0;
    button_overflow_hint[0]=0;
    if(menu) {
        draw_menu();
        if(mainmenu_ui_window_type_get()==MM_WINDOW_MAINMENU && !confirming_menu) {
            const char* version="v" ARCANUM_RENAISSANCE_VERSION;
            text_draw(0,version,canvas_w-text_measure(0,version)-16,
                canvas_h-fonts[0].size-16,MUTED);
        }
    }
    else {
        draw_floating_health();
        draw_world_bubbles();
        world_hover_rect=(SDL_FRect){0};
        if(!hud_region(mouse_x,mouse_y) && !hud)draw_world_hover();
        drawing_hud=true;
        bool panel_open=native_panel()!=0 && native_panel()!=4;
        if(hud && !panel_open && !journal) {
            if(tactical_active())draw_tactical_preview();
            if(tactical_active())draw_tactical_hud();else draw_hud();
        }
        draw_maintained_spells();
        if(hud && !journal && !native_panel())draw_tactical_log();
        draw_party();
        draw_quest_tracker();
        drawing_hud=false;
        drawing_play_panel=true;
        if(journal || native_panel())button_count=0;
        if(journal) draw_journal();
        draw_play_panels();
        draw_binding_bar();
        tutorial_draw_lesson();
        drawing_play_panel=false;
    }
    if(key_edit<0 && !*button_overflow_hint)for(int i=button_count-1;i>=0;i--)if(inside(buttons[i].rect,mouse_x,mouse_y)) {
        int action=buttons[i].action,binding=key_for_action(action);char hint[256]="";
        if(binding>=0)snprintf(hint,sizeof(hint),"%s [%s]",key_label(binding),key_name(binding));
        if(*hint)hud_control_hint(hint,buttons[i].rect,mouse_x,450);
        break;
    }
    if(!menu && !journal)draw_quickslot_hint();
    if(*button_overflow_hint) {
        float width=fminf(540,canvas_w-24);
        SDL_FRect box={fmaxf(12,fminf(canvas_w-width-12,mouse_x-width/2)),0,width,0};
        SDL_FRect content={box.x+12,0,width-24,0};
        int rows=menu_paragraph(button_overflow_hint,content,0,GOLD);
        if(rows>4)rows=4;
        box.h=rows*text_line_height()+16;box.y=fmaxf(8,fminf(canvas_h-box.h-8,mouse_y+24));
        hud_panel(box);content.y=box.y+8;content.h=box.h-16;
        menu_paragraph(button_overflow_hint,content,0,GOLD);
    }
    if(save_directory_open)save_directory_draw();
    pad_draw();
    SDL_SetRenderDrawBlendMode(renderer,old_blend);
    SDL_SetRenderLogicalPresentation(renderer,old_w,old_h,old_mode);
}

static void render_cursor(SDL_Renderer* target)
{
    if (!enabled || (gamepad.active && (!pad_cursor_mode || pad_radial || pad_binding.type)) || slide_ui_is_active() || tig_movie_is_playing()) return;
    renderer = target;
    update_geometry();
    int ww, wh, old_w, old_h;
    SDL_GetWindowSize(window, &ww, &wh);
    float x, y;
    SDL_GetMouseState(&x, &y);
    if (ww <= 0 || wh <= 0 || (!gamepad.active && SDL_GetMouseFocus() != window)) return;
    if(gamepad.active){x=mouse_x;y=mouse_y;}
    else {x *= canvas_w / ww; y *= canvas_h / wh;}
    SDL_RendererLogicalPresentation old_mode;
    SDL_GetRenderLogicalPresentation(renderer, &old_w, &old_h, &old_mode);
    SDL_SetRenderLogicalPresentation(renderer, (int)canvas_w, (int)canvas_h, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    if (native_menu() || journal || native_panel() || (hud && hud_region(x, y)))
        draw_art(0, (SDL_FRect){x, y, 28, 35}, true);
    else tig_mouse_display_native(renderer, x, y, 1.0f);
    SDL_SetRenderLogicalPresentation(renderer, old_w, old_h, old_mode);
}

static void search_focus(bool on)
{
    searching=on;
    if(on) SDL_StartTextInput(window); else SDL_StopTextInput(window);
}

static void save_settings(void)
{
    FILE* f=fopen("modern-ui/settings.ini.tmp","w");
    if(f) {
        fprintf(f,"TextScale=%d\nFollowCamera=%d\nSkipMapGeneration=%d\n",text_scale,(int)follow_camera,(int)skip_map_generation);
        if(fclose(f)==0) SDL_RenamePath("modern-ui/settings.ini.tmp","modern-ui/settings.ini");
    }
}

static void load_settings(void)
{
    text_scale=100;follow_camera=false;skip_map_generation=false;
    FILE* file=fopen("modern-ui/settings.ini","r");
    if(!file)return;
    char line[128];int value,legacy_buttons=0,legacy_book=0;bool explicit_scale=false;
    while(fgets(line,sizeof(line),file)) {
        if(sscanf(line,"TextScale=%d",&value)==1 && value>=75 && value<=150 && value%25==0){text_scale=value;explicit_scale=true;}
        else if(sscanf(line,"TextSize=%d",&value)==1 && value>=16 && value<=26)legacy_book=25*((value+2)/5);
        else if(sscanf(line,"ButtonTextScale=%d",&value)==1 && value>=75 && value<=150 && value%25==0)legacy_buttons=value;
        else if(sscanf(line,"SkipMapGeneration=%d",&value)==1)skip_map_generation=value==1;
        else if(sscanf(line,"FollowCamera=%d",&value)==1)follow_camera=value==1;
    }
    fclose(file);
    /* Keep the larger previous reading preference when migrating two controls. */
    if(!explicit_scale){text_scale=legacy_buttons?legacy_buttons:legacy_book?legacy_book:100;if(legacy_book>text_scale)text_scale=legacy_book;}
}

static void activate(int action)
{
    if(modern_combat_input_blocked())return;
    if((action>=2000 && action<2128) || action==2300 || action==2301){notebook_action(action);return;}
    if(maintained_action(action))return;
    if(party_action(action))return;
    if(tactical_action(action))return;
    if(panels_action(action))return;
    /* A conversation may begin between a HUD click and its deferred dispatch. */
    if(intgame_mode_get()==INTGAME_MODE_DIALOG) return;
    if(action>=100 && action<108) {
        chapter=action-100;spread=0;search[0]=0;quest_filter=0;dirty=true;search_focus(false);
    } else switch(action) {
    case 952: {
        if(!combat_input_ready(combat_input_actor()))break;
        TigMessage message={0};message.type=TIG_MESSAGE_KEYBOARD;
        message.data.keyboard.key=SDLK_A;message.data.keyboard.pressed=true;
        hotkey_ui_process_event(&message);
        break;
    }
    case 200: logbook_ui_close();break;
    case 201: search_focus(true);break;
    case 202: if(text_scale>75) {text_scale-=25;dirty=true;spread=0;save_settings();} break;
    case 203: if(text_scale<150) {text_scale+=25;dirty=true;spread=0;save_settings();} break;
    case 204: if(spread>0) spread--;break;
    case 205: if(spread+1<spread_count) spread++;break;
    case 210:case 211:case 212:case 213:case 214:quest_filter=action-210;spread=0;dirty=true;break;
    default:
        if(action>=300 && action<320) {
            modern_hotkey_activate(action-300);
        } else modern_intgame_action(action);
    }
}

static bool handle_event(SDL_Event* event)
{
    if(modern_pad_event(&gamepad,event))return true;
    hotbar_event(event);
    static bool captured_keys[SDL_SCANCODE_COUNT];
    bool keyboard = event->type == SDL_EVENT_KEY_DOWN || event->type == SDL_EVENT_KEY_UP;
    SDL_Scancode key = keyboard ? event->key.scancode : SDL_SCANCODE_UNKNOWN;
    bool valid_key = key > SDL_SCANCODE_UNKNOWN && key < SDL_SCANCODE_COUNT;

    if (tig_movie_is_playing()) {
        if (valid_key && event->type == SDL_EVENT_KEY_UP) captured_keys[key] = false;
        return false;
    }

    bool camera_consumed = tactical_camera_event(event);
    /* A key press belongs to the UI that consumed it, including its release.
     * Escape may close that UI before KEY_UP arrives; forwarding the release
     * would reopen the pause menu in the legacy game loop.
     */
    if (keyboard && valid_key && captured_keys[key]) {
        if (event->type == SDL_EVENT_KEY_UP) captured_keys[key] = false;
        return true;
    }
    bool consumed = camera_consumed || handle_ui_event(event);
    if (consumed && event->type == SDL_EVENT_KEY_DOWN && valid_key) captured_keys[key] = true;
    return consumed;
}

static unsigned follow_walk_taps;

static bool modern_camera_enabled(void)
{
    int mode=intgame_mode_get();
    return enabled && in_game && !mainmenu_ui_is_active() && !journal && !native_panel()
        && !slide_ui_is_active() && !searching && !menu_suspended
        && SDL_GetKeyboardFocus()==window && !SDL_TextInputActive(window)
        && !(SDL_GetModState()&(SDL_KMOD_CTRL|SDL_KMOD_ALT|SDL_KMOD_GUI))
        && (mode==INTGAME_MODE_MAIN || mode==INTGAME_MODE_SPELL || mode==INTGAME_MODE_SKILL || mode==INTGAME_MODE_ITEM);
}
bool modern_camera_key(int scancode)
{
    if(!modern_camera_enabled() || scancode<0 || scancode>=SDL_SCANCODE_COUNT)return false;
    const int directions[]={SDL_SCANCODE_W,SDL_SCANCODE_A,SDL_SCANCODE_S,SDL_SCANCODE_D};
    for(int i=0;i<4;i++)if(scancode==directions[i]) {
        int key=key_binding[KB_UP+i]&~KEY_SHIFT;
        return key_is(KB_UP+i,key,SDL_GetModState()) && SDL_GetKeyboardState(NULL)[key];
    }
    return false;
}

static bool handle_binding_event(SDL_Event* event)
{
    if((event->key.mod&(SDL_KMOD_CTRL|SDL_KMOD_ALT|SDL_KMOD_GUI)) || SDL_TextInputActive(window))return false;
    int key=event->key.scancode,mods=event->key.mod;
    if(key>=SDL_SCANCODE_1 && key<=SDL_SCANCODE_0 && !native_panel()
        && intgame_mode_get()!=INTGAME_MODE_DIALOG) {
        if(event->type==SDL_EVENT_KEY_DOWN && !event->key.repeat) {
            tactical_pressed_actor=combat_input_actor();
            pending_action=300+key-SDL_SCANCODE_1+((mods&SDL_KMOD_SHIFT)?10:0);
        }
        return true;
    }
    for(int i=KB_UP;i<=KB_RIGHT;i++)if(key_is(i,key,mods)) {
        if(!modern_camera_enabled())return false;
        if(event->type==SDL_EVENT_KEY_DOWN && !event->key.repeat && modern_follow_camera_active())
            follow_walk_taps|=1U<<(i-KB_UP);
        return true;
    }
    const int actions[]={2,0,1,3,6,5,8,9,951,950,1100,-1,-1,-1,-1,7,-1,952};
    int binding=-1;
    for(int i=0;i<KB_COUNT;i++)if(key_is(i,key,mods)){binding=i;break;}
    if(binding==KB_SORT)return true; /* Active only inside the inventory. */
    if(binding>=0) {
        if(event->type==SDL_EVENT_KEY_DOWN && !event->key.repeat && !native_panel() && intgame_mode_get()!=INTGAME_MODE_DIALOG) {
            tactical_pressed_actor=combat_input_actor();pending_action=actions[binding];
            if(tactical_active() && binding==KB_INVENTORY)pending_action=1104;
            if(tactical_active() && binding==KB_CHARACTER)pending_action=1105;
            if(binding==KB_END && !tactical_active())pending_action=-1;
        }
        return true;
    }
    /* Unassigned defaults must not trigger an engine shortcut. */
    for(int i=0;i<KB_COUNT;i++)if((i<KB_UP || i==KB_COMBAT || i==KB_LAST) && key_default(i)==key_chord(key,mods))return true;
    // The native A shortcut has moved to its own configurable binding.
    if(key==SDL_GetScancodeFromKey('a',NULL))return true;
    return false;
}

static bool handle_ui_event(SDL_Event* event)
{
    if(save_directory_open && save_directory_event(event))return true;
    if(album.pages) return credit_event(event);
    if(portrait_editor.active){
        int pw,ph;SDL_GetWindowSize(window,&pw,&ph);
        if(pw>0 && ph>0 && portrait_editor_event(event,pw,ph))return true;
    }
    if(key_options_event(event))return true;
    if(!mainmenu_ui_is_active() && tutorial_next_rect.w>0 &&
       (event->type==SDL_EVENT_MOUSE_BUTTON_DOWN || event->type==SDL_EVENT_MOUSE_BUTTON_UP)) {
        int w,h;SDL_GetWindowSize(window,&w,&h);
        static bool lesson_pressed;
        bool over=w>0 && h>0 && inside(tutorial_next_rect,event->button.x*canvas_w/w,event->button.y*canvas_h/h);
        if(event->type==SDL_EVENT_MOUSE_BUTTON_DOWN && over){lesson_pressed=event->button.button==SDL_BUTTON_LEFT;return true;}
        if(event->type==SDL_EVENT_MOUSE_BUTTON_UP && lesson_pressed){
            lesson_pressed=false;tutorial_skip=over;return true;
        }
    }
    if(inventory_sort_event(event))return true;
    if(slide_ui_is_active())return false;
    bool menu=native_menu();
    if(event->type==SDL_EVENT_WINDOW_MOUSE_LEAVE || event->type==SDL_EVENT_WINDOW_FOCUS_LOST)
        menu_hover_sound(-1);
    if(in_game && fonts[0].texture && !mainmenu_ui_is_active()
        && (event->type==SDL_EVENT_KEY_DOWN || event->type==SDL_EVENT_KEY_UP)
        && event->key.scancode==SDL_SCANCODE_F9) {
        if(event->type==SDL_EVENT_KEY_DOWN && !event->key.repeat) pending_action=999;
        return true;
    }
    if(!menu && panels_event(event))return true;
    if(!menu && party_event(event))return true;
    if(!menu && hud && !journal && !native_panel() && tactical_log_event(event))return true;
    if(world_zoom_event(event))return true;
    if(!menu && (!visible() || (!hud && !journal))) return false;
    int ww,wh;SDL_GetWindowSize(window,&ww,&wh);
    if(ww<=0 || wh<=0) return false;
    if(event->type==SDL_EVENT_MOUSE_MOTION) {
        mouse_x=event->motion.x*canvas_w/ww;mouse_y=event->motion.y*canvas_h/wh;
        if(menu)menu_hover_sound(hit(mouse_x,mouse_y));
        return menu; /* Block hover/clicks on the covered classic menu. */
    }
    if(event->type==SDL_EVENT_MOUSE_BUTTON_DOWN || event->type==SDL_EVENT_MOUSE_BUTTON_UP) {
        mouse_x=event->button.x*canvas_w/ww;mouse_y=event->button.y*canvas_h/wh;
        bool over=menu || journal || (hud && hud_region(mouse_x,mouse_y));
        if(event->button.down && over) {
            tactical_pressed_actor=combat_input_actor();
            click_captured=true;pressed_action=event->button.button==SDL_BUTTON_LEFT?hit(mouse_x,mouse_y):-1;
            if(pressed_action>=300 && pressed_action<320)pressed_action=300+(pressed_action-300)%10+hotbar_offset();
            if(menu)menu_button_sound(pressed_action,TIG_BUTTON_STATE_PRESSED);
            maintained_pressed_id=-1;
            if(pressed_action>=2500 && pressed_action<2505) {
                int index=maintained_page*(tactical_active()?5:3)+pressed_action-2500;
                if(index<maintained_count){maintained_pressed_id=maintained_ids[index];maintained_pressed_actor=maintained_actor;}
            }
            return true;
        }
        if(!event->button.down && click_captured) {
            int released_action=hit(mouse_x,mouse_y);
            if(released_action>=300 && released_action<320)released_action=300+(released_action-300)%10+hotbar_offset();
            if(event->button.button==SDL_BUTTON_LEFT && pressed_action==released_action) {
                if(menu)menu_button_sound(pressed_action,TIG_BUTTON_STATE_RELEASED);
                pending_action=pressed_action;
            }
            pressed_action=-1;click_captured=false;return true;
        }
        return menu || journal;
    }
    if(menu) {
        MainMenuWindowType type=mainmenu_ui_window_type_get();
        if(type==MM_WINDOW_MAINMENU && tutorial_invite && (event->type==SDL_EVENT_KEY_DOWN || event->type==SDL_EVENT_KEY_UP)) {
            if(event->type==SDL_EVENT_KEY_DOWN && !event->key.repeat) {
                if(event->key.scancode==SDL_SCANCODE_ESCAPE)pending_action=681;
                if(event->key.scancode==SDL_SCANCODE_RETURN)pending_action=680;
            }
            return true;
        }
        if(background_editor && event->type==SDL_EVENT_TEXT_INPUT) {background_editor_text(event->text.text,false);return true;}
        if(background_editor && (event->type==SDL_EVENT_KEY_DOWN || event->type==SDL_EVENT_KEY_UP)) {
            if(event->type==SDL_EVENT_KEY_DOWN && event->key.scancode==SDL_SCANCODE_BACKSPACE)background_editor_text("",true);
            if(event->type==SDL_EVENT_KEY_DOWN && !event->key.repeat) {
                if(event->key.scancode==SDL_SCANCODE_ESCAPE) pending_action=586;
                else if(event->key.scancode==SDL_SCANCODE_RETURN) {
                    if(background_text_field==2 || background_text_field==5)background_editor_text("\n",false);
                    else {background_text_field=0;SDL_StopTextInput(window);}
                }
                else if(event->key.scancode==SDL_SCANCODE_TAB)pending_action=background_text_field==1?590:589;
                else if(background_text_field && (event->key.mod&SDL_KMOD_CTRL)) {
                    if(event->key.key==SDLK_A)background_text_replace=true;
                    else if(event->key.key==SDLK_V) {
                        char* pasted=SDL_GetClipboardText();
                        if(pasted){background_editor_text(pasted,false);SDL_free(pasted);}
                    }
                }
            }
            return true;
        }
        if(background_editor && event->type==SDL_EVENT_MOUSE_WHEEL) {
            if(background_rules_mode>=2 && inside(background_rules_rect,mouse_x,mouse_y))pending_action=event->wheel.y>0?625:626;
            else if(inside(background_story_rect,mouse_x,mouse_y))pending_action=event->wheel.y>0?591:592;
            return true;
        }
        if(!confirming_menu && event->type==SDL_EVENT_TEXT_INPUT && name_focused) {
            menu_name_input(event->text.text,false);return true;
        }
        if(!confirming_menu && event->type==SDL_EVENT_MOUSE_WHEEL) {
            if(type==MM_WINDOW_LOAD_GAME || type==MM_WINDOW_SAVE_GAME)pending_action=event->wheel.y>0?560:561;
            else pending_action=event->wheel.y>0?540:541;
            return true;
        }
        if(!confirming_menu && name_focused && event->type==SDL_EVENT_KEY_DOWN) {
            if(event->key.scancode==SDL_SCANCODE_ESCAPE || event->key.scancode==SDL_SCANCODE_RETURN || event->key.scancode==SDL_SCANCODE_TAB) {
                menu_name_focus(false);
                if(type==MM_WINDOW_SAVE_GAME && event->key.scancode==SDL_SCANCODE_RETURN && !event->key.repeat)pending_action=500;
            }
            else if(event->key.scancode==SDL_SCANCODE_BACKSPACE)menu_name_input("",true);
            else if(event->key.scancode==SDL_SCANCODE_A && (event->key.mod&SDL_KMOD_CTRL))name_replace=true;
            return true;
        }
        if(event->type==SDL_EVENT_KEY_DOWN || event->type==SDL_EVENT_KEY_UP) {
            if(event->type==SDL_EVENT_KEY_DOWN && !event->key.repeat) {
                MainMenuWindowType type=mainmenu_ui_window_type_get();
                if(confirming_menu) {
                    if(event->key.scancode==SDL_SCANCODE_ESCAPE || event->key.scancode==SDL_SCANCODE_N) pending_action=451;
                    if(event->key.scancode==SDL_SCANCODE_RETURN || event->key.scancode==SDL_SCANCODE_Y) pending_action=450;
                } else if(event->key.scancode==SDL_SCANCODE_ESCAPE) {
                    if(modern_graphics.deadline) pending_action=416;
                    else if(type==MM_WINDOW_MAINMENU_IN_PLAY || type==MM_WINDOW_MAINMENU_IN_PLAY_LOCKED || type==MM_WINDOW_26)
                        pending_action=500+sub_5496C0(type)->num_buttons-1;
                    else if(type!=MM_WINDOW_MAINMENU) pending_action=405;
                } else if(event->key.scancode==SDL_SCANCODE_RETURN && modern_graphics.deadline) pending_action=415;
                else if(type==MM_WINDOW_LOAD_GAME || type==MM_WINDOW_SAVE_GAME) {
                    int selected=sub_5496C0(type)->selected_index;
                    if(event->key.scancode==SDL_SCANCODE_UP && selected>0) {
                        modern_mainmenu_save_select(selected-1);save_page=(selected-1)/8;thumbnail_index=-2;
                    } else if(event->key.scancode==SDL_SCANCODE_DOWN && selected+1<sub_5496C0(type)->cnt) {
                        modern_mainmenu_save_select(selected+1);save_page=(selected+1)/8;thumbnail_index=-2;
                    } else if(event->key.scancode==SDL_SCANCODE_RETURN
                        && (type==MM_WINDOW_SAVE_GAME ? selected>=0 : modern_mainmenu_save_info() && modern_mainmenu_save_info()->version==25))pending_action=500;
                    else if(event->key.scancode==SDL_SCANCODE_PAGEUP)pending_action=560;
                    else if(event->key.scancode==SDL_SCANCODE_PAGEDOWN)pending_action=561;
                } else if(type==MM_WINDOW_PREGEN_CHAR) {
                    if(event->key.scancode==SDL_SCANCODE_LEFT)pending_action=502;
                    if(event->key.scancode==SDL_SCANCODE_RIGHT)pending_action=503;
                    if(event->key.scancode==SDL_SCANCODE_RETURN)pending_action=500;
                } else if(type==MM_WINDOW_NEW_CHAR && event->key.scancode==SDL_SCANCODE_TAB)pending_action=522;
                else if(event->key.scancode==SDL_SCANCODE_PAGEUP)pending_action=540;
                else if(event->key.scancode==SDL_SCANCODE_PAGEDOWN)pending_action=541;
            }
            return true;
        }
        return event->type==SDL_EVENT_MOUSE_WHEEL || event->type==SDL_EVENT_TEXT_INPUT;
    }
    if(event->type==SDL_EVENT_MOUSE_WHEEL && journal) {
        if(event->wheel.y<0 && spread+1<spread_count) spread++;
        if(event->wheel.y>0 && spread>0) spread--;
        return true;
    }
    if(event->type==SDL_EVENT_TEXT_INPUT && searching) {
        if(strlen(search)+strlen(event->text.text)<sizeof(search)) SDL_strlcat(search,event->text.text,sizeof(search));
        dirty=true;spread=0;return true;
    }
    if(event->type==SDL_EVENT_KEY_DOWN || event->type==SDL_EVENT_KEY_UP) {
        bool down=event->type==SDL_EVENT_KEY_DOWN;
        SDL_Scancode key=event->key.scancode;
        if(journal) {
            if(down && !event->key.repeat) {
                if(key==SDL_SCANCODE_ESCAPE || (key==SDL_SCANCODE_SPACE && !searching)) {
                    if(searching) search_focus(false);else pending_action=200;
                } else if(searching && key==SDL_SCANCODE_BACKSPACE) {
                    size_t n=strlen(search);
                    if(n) {do {n--;} while(n>0 && ((unsigned char)search[n]&0xC0)==0x80);search[n]=0;dirty=true;spread=0;}
                } else if(searching && key==SDL_SCANCODE_RETURN) search_focus(false);
                else if(!searching) {
                    if(key_is(KB_JOURNAL,key,event->key.mod)) pending_action=200;
                    if(key==SDL_SCANCODE_RIGHT || key==SDL_SCANCODE_PAGEDOWN) pending_action=205;
                    if(key==SDL_SCANCODE_LEFT || key==SDL_SCANCODE_PAGEUP) pending_action=204;
                }
            }
            return true;
        }
        return handle_binding_event(event);
    }
    return false;
}

static SDL_Texture* make_material(bool paper)
{
    Uint32 pixels[256*256];
    unsigned noise=0x5A37;
    for(int y=0;y<256;y++) for(int x=0;x<256;x++) {
        noise=noise*1664525u+1013904223u;
        int n=(int)((noise>>24)&15)-7;
        int grain=(int)(7*sin(y*.7+sin(x*.04)*2)+4*sin(y*.13+x*.01));
        int r=paper?217+n:49+n/2+grain;
        int g=paper?202+n:31+n/3+grain/2;
        int b=paper?168+n:21+n/4+grain/3;
        pixels[y*256+x]=0xFF000000u|((Uint32)r<<16)|((Uint32)g<<8)|(Uint32)b;
    }
    return rgba_texture(256,256,pixels);
}

bool modern_ui_init(void)
{
    modern_health_reset();
    if(SDL_getenv("ARCANUM_LEGACY_UI")) return false;
    if(tig_video_renderer_get(&renderer)!=TIG_OK || tig_video_window_get(&window)!=TIG_OK) return false;
    book_font_data=SDL_LoadFile("modern-ui/Book.ttf",&book_font_size);
    if(!book_font_data) {modern_ui_exit();return false;}
    load_settings();
    key_load();
    modern_pad_init(&gamepad);
    pad_load();
    update_geometry();
    if(!fonts[0].texture || !fonts[1].texture || !fonts[2].texture || !fonts[3].texture
        || !fonts[BUTTON_FONT].texture || !fonts[MENU_BUTTON_FONT].texture) {modern_ui_exit();return false;}
    wood_texture=make_material(false);paper_texture=make_material(true);
    SDL_Surface* background=SDL_LoadPNG("modern-ui/menu-background.png");
    if(background) {
        menu_background_width=(float)background->w;menu_background_height=(float)background->h;
        menu_background=SDL_CreateTextureFromSurface(renderer,background);
        SDL_DestroySurface(background);
    }
    SDL_Surface* main_menu=SDL_LoadPNG("modern-ui/main-menu.png");
    if(main_menu) {
        main_menu_width=(float)main_menu->w;main_menu_height=(float)main_menu->h;
        main_menu_texture=SDL_CreateTextureFromSurface(renderer,main_menu);
        SDL_DestroySurface(main_menu);
        if(main_menu_texture)SDL_SetTextureScaleMode(main_menu_texture,SDL_SCALEMODE_LINEAR);
    }
    SDL_Surface* single_player=SDL_LoadPNG("modern-ui/single-player.png");
    if(single_player) {
        single_player_width=(float)single_player->w;single_player_height=(float)single_player->h;
        single_player_texture=SDL_CreateTextureFromSurface(renderer,single_player);
        SDL_DestroySurface(single_player);
        if(single_player_texture)SDL_SetTextureScaleMode(single_player_texture,SDL_SCALEMODE_LINEAR);
    }
    SDL_Surface* hud_surface=SDL_LoadPNG("modern-ui/hud-atlas.png");
    if(hud_surface) {
        hud_atlas_width=(float)hud_surface->w;hud_atlas_height=(float)hud_surface->h;
        hud_atlas=SDL_CreateTextureFromSurface(renderer,hud_surface);
        SDL_DestroySurface(hud_surface);
        if(hud_atlas)SDL_SetTextureScaleMode(hud_atlas,SDL_SCALEMODE_LINEAR);
    }
    SDL_Surface* top_bar=SDL_LoadPNG("modern-ui/top-bar.png");
    if(top_bar) {
        top_bar_texture=SDL_CreateTextureFromSurface(renderer,top_bar);
        SDL_DestroySurface(top_bar);
        if(top_bar_texture)SDL_SetTextureScaleMode(top_bar_texture,SDL_SCALEMODE_LINEAR);
    }
    bottom_bar_load();
    SDL_Surface* play_panel=SDL_LoadPNG("modern-ui/play-panel.png");
    if(play_panel) {
        play_panel_texture=SDL_CreateTextureFromSurface(renderer,play_panel);
        SDL_DestroySurface(play_panel);
        if(play_panel_texture)SDL_SetTextureScaleMode(play_panel_texture,SDL_SCALEMODE_LINEAR);
    }
    SDL_Surface* inventory_actions=SDL_LoadPNG("modern-ui/inventory-actions.png");
    if(inventory_actions) {
        inventory_actions_texture=SDL_CreateTextureFromSurface(renderer,inventory_actions);
        SDL_DestroySurface(inventory_actions);
        if(inventory_actions_texture)SDL_SetTextureScaleMode(inventory_actions_texture,SDL_SCALEMODE_LINEAR);
    }
    SDL_Surface* controls=SDL_LoadPNG("modern-ui/control-icons.png");
    if(controls) {
        control_icons_texture=SDL_CreateTextureFromSurface(renderer,controls);
        SDL_DestroySurface(controls);
        if(control_icons_texture) {
            SDL_SetTextureScaleMode(control_icons_texture,SDL_SCALEMODE_LINEAR);
            SDL_SetTextureBlendMode(control_icons_texture,SDL_BLENDMODE_BLEND);
        }
    }
    SDL_Surface* skill_icons=SDL_LoadPNG("modern-ui/skill-icons.png");
    if(skill_icons) {
        skill_icons_texture=SDL_CreateTextureFromSurface(renderer,skill_icons);
        SDL_DestroySurface(skill_icons);
        if(skill_icons_texture)SDL_SetTextureScaleMode(skill_icons_texture,SDL_SCALEMODE_LINEAR);
    }
    mes_load("mes\\OptionsOffOn.mes",&option_boolean_file);
    enabled=true;
    combat_tactical_enable();
    if(SDL_getenv("ARCANUM_UI_SELFTEST")) verify_text_layout();
    tig_video_set_overlay(render_overlay);
    tig_video_set_cursor_overlay(render_cursor);
    tig_message_set_native_filter(handle_event);
    tig_debug_printf("Arcanum Modern: native interface initialized.\n");
    return true;
}

bool modern_ui_enabled(void) {return enabled;}
bool modern_ui_take_pause_request(void) {bool requested=pad_pause_request;pad_pause_request=false;return requested;}
void modern_ui_gamepad_barrier(void) {modern_pad_barrier(&gamepad);}

typedef struct FollowWalk {
    int64_t pc, destination;
    int direction;
    AnimID id;
} FollowWalk;

/* Log only routing changes and path attempts, never names, positions or save data. */
static void follow_walk_log(const char* event,int64_t actor,int direction,unsigned held,unsigned taps,int outcome)
{
    int saved_errno=errno;
    FILE* log=fopen("ArcanumModern/follow-input.log","ab+");
    if(log){
        fseek(log,0,SEEK_END);
        if(ftell(log)>=1024*1024){
            fclose(log);log=NULL;
            if(remove("ArcanumModern/follow-input.previous.log")==0 || errno==ENOENT){
                if(rename("ArcanumModern/follow-input.log","ArcanumModern/follow-input.previous.log")==0)
                    log=fopen("ArcanumModern/follow-input.log","ab");
            }
        }
        if(log){
            fprintf(log,"ticks_ms=%llu event=%s actor=%llu hero=%llu direction=%d held=%u taps=%u outcome=%d\n",
                (unsigned long long)SDL_GetTicks(),event,(unsigned long long)actor,
                (unsigned long long)player_get_local_pc_obj(),direction,held,taps,outcome);
            fclose(log);
        }
    }
    errno=saved_errno;
}

static FollowWalk follow_walk;

static AnimRunInfo* follow_walk_animation(void)
{
    AnimRunInfo* run;
    if (!follow_walk.pc || !anim_id_to_run_info(&follow_walk.id,&run)
        || run->anim_obj!=follow_walk.pc
        || (run->goals[0].type!=AG_MOVE_TO_TILE && run->goals[0].type!=AG_RUN_TO_TILE)
        || run->goals[0].params[AGDATA_TARGET_TILE].loc!=follow_walk.destination) return NULL;
    return run;
}

static void follow_walk_stop(void)
{
    AnimRunInfo* run=follow_walk_animation();
    if (run && obj_handle_is_valid(follow_walk.pc)) {
        // Finish the step already in progress. Keep its animation and offsets.
        AnimPath* path=&run->path;
        int64_t stop=path->field_E8;
        if (stop && path->curr>=0 && path->curr<path->max && path->max<=sizeof(path->rotations)) {
            for (int i=0;i<=path->curr;i++) location_in_dir(stop,path->rotations[i],&stop);
            if (!tig_net_is_active())path->max=path->curr+1;
        } else {
            int64_t tile=obj_field_int64_get(follow_walk.pc,OBJ_F_LOCATION);
            if (!location_in_dir(tile,follow_walk.direction,&stop))stop=tile;
        }
        if (stop!=follow_walk.destination)anim_goal_move_to_tile(follow_walk.pc,stop);
    }
    follow_walk.pc=0;
}

/* The native pathfinder accepts arbitrary tile destinations. Keep the complete
 * stick vector rather than quantizing it to the eight keyboard directions. */
static bool pad_walk_tick(void)
{
    static bool walking,running;
    static ModernPadVector previous;
    static Uint64 retry_at;
    ModernPadVector stick=gamepad.left;
    bool allowed=gamepad.enabled && gamepad.active && gamepad.focused && pad_world_ready()
        && !pad_radial && !tactical_active() && (intgame_mode_get()==INTGAME_MODE_MAIN || pad_aiming());
    int64_t actor=follow_control_actor();
    if(!allowed || !stick.length || !actor || !critter_is_active(actor)) {
        if(walking){follow_walk_log("pad-stop",actor,-1,0,0,allowed);follow_walk_stop();}
        walking=false;return false;
    }
    bool run=stick.length>=0.65f && critter_encumbrance_level_get(actor)<4;
    if(!walking || follow_walk.pc!=actor || running!=run) {
        if(!walking || running!=run)follow_walk_log("pad-route",actor,-1,0,0,run);
        follow_walk_stop();retry_at=0;
    }
    walking=true;running=run;
    Uint64 now=SDL_GetTicks();
    if(now<retry_at)return true;
    retry_at=now+100;
    int64_t tile=obj_field_int64_get(actor,OBJ_F_LOCATION);
    if(follow_walk_animation() && location_dist(tile,follow_walk.destination)>2
        && fabsf(stick.x-previous.x)+fabsf(stick.y-previous.y)<0.12f)return true;
    previous=stick;
    int64_t sx,sy;location_xy(tile,&sx,&sy);
    float dx=stick.x/stick.length,dy=stick.y/stick.length;
    for(float distance=100+220*stick.length;distance>=40;distance-=40) {
        int64_t destination;
        if(!location_at(sx+40+(int)(dx*distance),sy+20+(int)(dy*distance),&destination) || destination==tile)continue;
        AnimPath path;
        if(!anim_preview_path(actor,destination,false,&path) || path.max>location_dist(tile,destination)+1)continue;
        bool moved=run?anim_goal_run_to_tile(actor,destination):anim_goal_walk_to_tile(actor,destination);
        follow_walk_log("pad-path",actor,location_rot(tile,destination),0,0,moved);
        if(moved && sub_423300(actor,&follow_walk.id)) {
            follow_walk.pc=actor;follow_walk.destination=destination;follow_walk.direction=location_rot(tile,destination);
            modern_map_route_cancel_tracking();
        }
        return true;
    }
    follow_walk_log("pad-blocked",actor,-1,0,0,0);
    follow_walk_stop();return true;
}

static void follow_walk_tick(void)
{
    if(pad_walk_tick()){follow_walk_taps=0;return;}
    static Uint64 retry_at;
    static int previous_direction=-1;
    static int64_t previous_actor;
    int64_t pc=follow_control_actor();
    unsigned held=0,taps=follow_walk_taps;
    follow_walk_taps=0;
    int direction=-1;
    if (modern_follow_camera_active() && modern_camera_enabled() && intgame_mode_get()==INTGAME_MODE_MAIN) {
        const int keys[]={SDL_SCANCODE_W,SDL_SCANCODE_A,SDL_SCANCODE_S,SDL_SCANCODE_D};
        for(int i=0;i<4;i++)if(modern_camera_key(keys[i]))held|=1U<<i;
        unsigned input=held ? held : taps;
        int x=((input & 8)!=0)-((input & 2)!=0);
        int y=((input & 4)!=0)-((input & 1)!=0);
        static const int directions[3][3]={{7,0,1},{6,-1,2},{5,4,3}};
        direction=directions[y+1][x+1];
    }
    if (direction!=previous_direction || pc!=previous_actor) {
        if(direction>=0 || previous_direction>=0)follow_walk_log("route",pc,direction,held,taps,0);
        follow_walk_stop();
        previous_actor=pc;
        previous_direction=direction;
        retry_at=0;
    }
    if (direction<0)return;
    if (!pc || !critter_is_active(pc)) {follow_walk_stop();return;}
    int64_t tile=obj_field_int64_get(pc,OBJ_F_LOCATION);
    if (follow_walk_animation() && location_dist(tile,follow_walk.destination)>2)return;
    Uint64 now=SDL_GetTicks();
    if (now<retry_at)return;
    retry_at=now+100;
    // Give the native walker a continuous straight path. Renew it before
    // the last tile, when the engine would otherwise return to its idle pose.
    for (int steps=held ? 8 : 1; steps>0; --steps) {
        int64_t destination;
        AnimPath path;
        if (!location_in_range(tile,direction,steps,&destination)
            || !anim_preview_path(pc,destination,false,&path) || path.max>steps)continue;
        bool straight=true;
        for (int i=0;i<path.max;i++)if(path.rotations[i]!=direction)straight=false;
        if (!straight)continue;
        if (destination==follow_walk.destination && follow_walk_animation())return;
        bool moved=anim_goal_move_to_tile(pc,destination) && sub_423300(pc,&follow_walk.id);
        follow_walk_log("path",pc,direction,held,taps,moved);
        if (moved) {
            follow_walk.pc=pc;
            follow_walk.direction=direction;
            follow_walk.destination=destination;
        }
        return;
    }
    follow_walk_log("blocked",pc,direction,held,taps,0);
}

void modern_ui_tick(void)
{
    modern_ui_menu_tick();
    modern_map_route_tick();
    tactical_tick();
    follow_walk_tick();
    if(pending_action==999 && tactical_active())pending_action=-1;
    if(pending_action==999) {
        pending_action=-1;
        if(journal) logbook_ui_close();
        enabled=!enabled;
        tig_video_set_cursor_overlay(enabled ? render_cursor : NULL);
        tig_window_invalidate_rect(NULL);
        modern_map_action(8);
        if(!enabled) {modern_intgame_hud_hide(false);hud=false;}
    }
    world_zoom_sync();
    modern_sleep_sync(enabled);
    modern_fate_sync(enabled);
    modern_bubbles_sync(enabled);
    modern_written_sync(enabled);
    if(!enabled) {modern_followers_sync(false);return;}
    in_game=true;
    panels_tick();
    if(pending_action>=0) {int action=pending_action;pending_action=-1;activate(action);}
    bool active=visible();
    hud=active && !intgame_is_compact_interface()
        /* Dialogue choices live in the world window, independently of the bars.
         * Keep our HUD when an NPC starts talking (including the opening scene).
         */
        && (intgame_mode_get()==INTGAME_MODE_MAIN || intgame_mode_get()==INTGAME_MODE_DIALOG || intgame_mode_get()==INTGAME_MODE_SPELL || intgame_mode_get()==INTGAME_MODE_SKILL || intgame_mode_get()==INTGAME_MODE_ITEM || journal)
        && iso_interface_window_get()==ROTWIN_TYPE_MSG;
    modern_intgame_hud_hide(hud || journal || native_panel());
    if(hud && !journal && !native_panel() && !mainmenu_ui_is_active() && intgame_mode_get()==INTGAME_MODE_MAIN)
        modern_intgame_cursor_sync();
    party_tick();
}

void modern_ui_journal_open(void)
{
    journal=true;spread=0;dirty=true;search[0]=0;quest_filter=0;
    tig_mouse_set_button(TIG_MOUSE_BUTTON_LEFT,false);
}

void modern_ui_journal_close(void)
{
    journal=false;search_focus(false);dirty=true;
}

void modern_ui_message(const char* text)
{
    if(!enabled || !text || !*text) return;
    from_game(text,message_text,sizeof(message_text));message_time=SDL_GetTicks();
    for(char* p=message_text;*p;p++) if(*p=='\n' || *p=='\r') *p=' ';
}

void modern_ui_exit(void)
{
    save_directory_shutdown();
    modern_pad_exit(&gamepad);
    modern_health_reset();
    tutorial_exit();
    SDL_SetAtomicInt(&portrait_picker.alive,0);
    if(SDL_GetAtomicInt(&portrait_picker.state)==2) {
        SDL_free(portrait_picker.path);portrait_picker.path=NULL;SDL_SetAtomicInt(&portrait_picker.state,0);
    }
    portrait_editor_close();
    tactical_portraits_clear();
    if(option_boolean_file!=MES_FILE_HANDLE_INVALID){mes_unload(option_boolean_file);option_boolean_file=MES_FILE_HANDLE_INVALID;}
    modern_graphics_cancel();
    tig_video_set_overlay(NULL);tig_video_set_cursor_overlay(NULL);tig_message_set_native_filter(NULL);
    for(int i=0;i<FONT_COUNT;i++) {SDL_DestroyTexture(fonts[i].texture);fonts[i].texture=NULL;}
    for(int i=0;i<art_count;i++) SDL_DestroyTexture(arts[i].texture);
    art_count=0;
    SDL_DestroyTexture(wood_texture);SDL_DestroyTexture(paper_texture);
    SDL_DestroyTexture(menu_background);menu_background=NULL;
    SDL_DestroyTexture(main_menu_texture);main_menu_texture=NULL;
    SDL_DestroyTexture(single_player_texture);single_player_texture=NULL;
    SDL_DestroyTexture(top_bar_texture);top_bar_texture=NULL;
    SDL_DestroyTexture(bottom_bar_texture);bottom_bar_texture=NULL;
    for(int i=0;i<2;i++){SDL_DestroyTexture(bottom_bar_liquid[i]);bottom_bar_liquid[i]=NULL;}
    SDL_DestroyTexture(hud_atlas);hud_atlas=NULL;drawing_hud=false;
    SDL_DestroyTexture(play_panel_texture);play_panel_texture=NULL;drawing_play_panel=false;
    SDL_DestroyTexture(skill_icons_texture);skill_icons_texture=NULL;
    SDL_DestroyTexture(control_icons_texture);control_icons_texture=NULL;
    SDL_DestroyTexture(map_texture);map_texture=NULL;
    map_cache_clear();
    SDL_DestroyTexture(inventory_actions_texture);inventory_actions_texture=NULL;
    SDL_DestroyTexture(portrait_texture);portrait_texture=NULL;portrait_number=-1;
    SDL_DestroyTexture(save_texture);save_texture=NULL;thumbnail_index=-2;
    wood_texture=paper_texture=NULL;
    SDL_free(book_font_data);
    book_font_data=NULL;
    free(lines);lines=NULL;line_count=line_capacity=0;
    enabled=false;
}

/* Optional QA captures exercise the real journal at native display resolutions. */
static void capture_reviews(void)
{
    const char* directory=SDL_getenv("ARCANUM_UI_CAPTURE_DIR");
    SDL_Surface* background=SDL_RenderReadPixels(renderer,NULL);
    if(!background) {captured=true;return;}
    SDL_Texture* bg=SDL_CreateTextureFromSurface(renderer,background);
    SDL_DestroySurface(background);
    if(!bg) {captured=true;return;}
    SDL_Texture* previous=SDL_GetRenderTarget(renderer);
    int ow,oh;SDL_RendererLogicalPresentation mode;
    SDL_GetRenderLogicalPresentation(renderer,&ow,&oh,&mode);
    const int sizes[][2]={{1920,1080},{2560,1440},{3840,2160},{1280,1024}};
    capturing=true;
    for(int i=0;i<4;i++) {
        int w=sizes[i][0],h=sizes[i][1];
        SDL_Texture* target=SDL_CreateTexture(renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_TARGET,w,h);
        if(!target) continue;
        SDL_SetRenderTarget(renderer,target);
        SDL_SetRenderLogicalPresentation(renderer,w,h,SDL_LOGICAL_PRESENTATION_DISABLED);
        SDL_RenderTexture(renderer,bg,NULL,NULL);
        render_overlay(renderer);
        SDL_Surface* result=SDL_RenderReadPixels(renderer,NULL);
        if(result) {
            char path[1024];snprintf(path,sizeof(path),"%s/journal-%dx%d.bmp",directory,w,h);
            SDL_SaveBMP(result,path);SDL_DestroySurface(result);
            tig_debug_printf("Modern UI capture: %dx%d, %d journal lines, %d spreads\n",w,h,(int)line_count,spread_count);
        }
        SDL_SetRenderTarget(renderer,previous);
        SDL_DestroyTexture(target);
    }
    SDL_SetRenderLogicalPresentation(renderer,ow,oh,mode);
    SDL_DestroyTexture(bg);
    capturing=false;captured=true;dirty=true;
}

/* Verify encoding, accent-insensitive search and lossless wrapping at each width. */
static void verify_text_layout(void)
{
    char converted[128],normalized[128];
    from_game("Une qu\xEAte, une cl\xE9.",converted,sizeof(converted));
    fold(converted,normalized,sizeof(normalized));
    if(strcmp(normalized,"une quete, une cle.")!=0) {
        tig_debug_printf("MODERN UI TEST FAILED: encoding/search\n");exit(EXIT_FAILURE);
    }
    char sample[12000],original[12000],rejoined[12000];
    SDL_strlcpy(sample,"1 janvier 1885\n",sizeof(sample));
    for(int i=0;i<60;i++) SDL_strlcat(sample,"Une clé oubliée mène à une quête. ",sizeof(sample));
    for(int i=0;i<400;i++) SDL_strlcat(sample,"w",sizeof(sample));
    SDL_strlcat(sample," fin.",sizeof(sample));
    size_t k=0;
    for(const char* p=sample;*p;p++) if(*p!=' ' && *p!='\n' && *p!='\r') original[k++]=*p;
    original[k]=0;
    float saved_width=text_width;
    const float widths[]={180,260,360,480};
    for(int w=0;w<4;w++) {
        text_width=widths[w];line_count=0;wrap_text(sample,0);k=0;
        for(size_t i=0;i<line_count;i++) {
            if(text_measure(lines[i].heading?0:1,lines[i].text)>text_width+.01f) {
                tig_debug_printf("MODERN UI TEST FAILED: line overflow\n");exit(EXIT_FAILURE);
            }
            for(const char* p=lines[i].text;*p;p++) if(*p!=' ') rejoined[k++]=*p;
        }
        rejoined[k]=0;
        if(strcmp(original,rejoined)!=0) {
            tig_debug_printf("MODERN UI TEST FAILED: text lost during wrapping\n");exit(EXIT_FAILURE);
        }
    }
    text_width=saved_width;line_count=0;dirty=true;
    tig_debug_printf("MODERN UI TEST PASS: CP1252 accents, search normalization, lossless wrapping at 4 widths\n");
}

#include "modern_map_startup.inc"
