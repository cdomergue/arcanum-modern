/* Run in a newly created, empty disposable directory. No game data required. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>
#include <tig/tig.h>
#include "game/modern_save_directory.h"
const char* gamelib_current_module_name_get(void){return "Arcanum";}
const char* gamelib_default_module_name_get(void){return "Arcanum";}
#undef assert
#define assert(x) do{if(!(x)){fprintf(stderr,"FAIL %d: %s (%s)\n",__LINE__,#x,SDL_GetError());return 3;}}while(0)
static bool write_file(const char* path,const char* text)
{
    SDL_IOStream* f=SDL_IOFromFile(path,"wb");if(!f)return false;
    bool ok=SDL_WriteIO(f,text,strlen(text))==strlen(text);return SDL_CloseIO(f) && ok;
}
static bool expect(const char* path,const char* text)
{
    size_t size;char* bytes=SDL_LoadFile(path,&size);
    bool ok=bytes && size==strlen(text) && !memcmp(bytes,text,size);SDL_free(bytes);return ok;
}
static bool exists(const char* path){SDL_PathInfo info;return SDL_GetPathInfo(path,&info);}
int main(void)
{
    assert(!exists("modules") && !exists("modern-ui"));
    assert(SDL_CreateDirectory("modules/Arcanum/Save/Current"));
    assert(SDL_CreateDirectory("modules/Vormantown/Save"));
    assert(SDL_CreateDirectory("first-é") && SDL_CreateDirectory("second") && SDL_CreateDirectory("conflict") && SDL_CreateDirectory("blocked"));
    assert(write_file("modules/Arcanum/Save/Slot0000Test.gsi","metadata"));
    assert(write_file("modules/Arcanum/Save/Slot0000.tfaf","archive"));
    assert(write_file("modules/Arcanum/Save/Slot0000.tfai","index"));
    assert(write_file("modules/Arcanum/Save/Current/live.sav","session"));
    assert(write_file("modules/Vormantown/Save/Slot0000Test.gsi","other module"));
    modern_save_directory_init();assert(!*modern_save_directory_get());
    assert(modern_save_directory_change("first-é",true)==SAVE_DIRECTORY_OK);modern_save_directory_init();
    assert(*modern_save_directory_get());
    assert(expect("first-é/Arcanum/Slot0000Test.gsi","metadata"));
    assert(expect("first-é/Vormantown/Slot0000Test.gsi","other module"));
    assert(!exists("modules/Arcanum/Save/Slot0000.tfaf"));
    assert(expect("modules/Arcanum/Save/Current/live.sav","session"));
    assert(!exists("first-é/Arcanum/Current"));
    char resolved[TIG_MAX_PATH];
    assert(modern_save_directory_resolve(".\\Modules\\Vormantown\\Save\\Slot0000Test.gsi",resolved,sizeof(resolved)));
    assert(expect(resolved,"other module"));
    assert(modern_save_directory_resolve("Save\\Current\\live.sav",resolved,sizeof(resolved)) && !strcmp(resolved,"Save\\Current\\live.sav"));
    assert(!modern_save_directory_resolve("Save\\..\\outside",resolved,sizeof(resolved)));
    /* Exercise the actual TIG entry points, including lists, rename and BMP-like files. */
    /* Register only this fixture; tig_file_init additionally requires tig.dat. */
    assert(tig_file_repository_add("./modules/Arcanum"));
    TigFile* file=tig_file_fopen("save\\Slot0000Test.gsi","rb");assert(file);
    char bytes[16]={0};assert(tig_file_fread(bytes,1,8,file)==8 && !strcmp(bytes,"metadata"));tig_file_fclose(file);
    TigFileList list;tig_file_list_create(&list,"save\\slot*.gsi");assert(list.count==1);tig_file_list_destroy(&list);
    file=tig_file_fopen("save\\test.bmp","wb");assert(file);assert(tig_file_fwrite("bmp",1,3,file)==3);tig_file_fclose(file);
    assert(tig_file_rename("save\\test.bmp","save\\renamed.bmp")==0 && expect("first-é/Arcanum/renamed.bmp","bmp"));
    assert(tig_file_remove("save\\renamed.bmp")==0);
    assert(tig_file_archive("save\\test-archive","Save\\Current"));
    assert(exists("first-é/Arcanum/test-archive.tfaf"));
    assert(tig_file_mkdir("Save\\Current\\restore"));
    assert(tig_file_unarchive("save\\test-archive","Save\\Current\\restore"));
    assert(expect("modules/Arcanum/Save/Current/restore/live.sav","session"));
    assert(SDL_CreateDirectory("conflict/Arcanum"));
    assert(write_file("conflict/Arcanum/Slot0000Test.gsi","destination"));
    assert(modern_save_directory_change("conflict",true)==SAVE_DIRECTORY_CONFLICT);
    assert(expect("conflict/Arcanum/Slot0000Test.gsi","destination"));
    assert(expect("first-é/Arcanum/Slot0000Test.gsi","metadata"));
    /* Settings failure rolls publication back and leaves source files intact. */
    assert(SDL_RenamePath("modern-ui/save-directory.txt","modern-ui/saved-setting"));
    assert(SDL_CreateDirectory("modern-ui/save-directory.txt"));
    assert(modern_save_directory_change("blocked",true)==SAVE_DIRECTORY_CONFIG_ERROR);
    assert(expect("first-é/Arcanum/Slot0000Test.gsi","metadata"));
    assert(!exists("blocked/Arcanum/Slot0000Test.gsi"));
    assert(SDL_RemovePath("modern-ui/save-directory.txt"));
    assert(SDL_RenamePath("modern-ui/saved-setting","modern-ui/save-directory.txt"));
    assert(modern_save_directory_change("first-é",false)==SAVE_DIRECTORY_UNCHANGED);
    assert(modern_save_directory_change("modules/Arcanum/Save",true)==SAVE_DIRECTORY_INVALID);
    assert(modern_save_directory_change("second",false)==SAVE_DIRECTORY_OK);modern_save_directory_init();
    assert(expect("first-é/Arcanum/Slot0000Test.gsi","metadata") && !exists("second/Arcanum/Slot0000Test.gsi"));
    assert(modern_save_directory_change("first-é",false)==SAVE_DIRECTORY_OK);modern_save_directory_init();
    assert(modern_save_directory_change("",true)==SAVE_DIRECTORY_OK);modern_save_directory_init();
    assert(!*modern_save_directory_get());
    assert(expect("modules/Arcanum/Save/Slot0000Test.gsi","metadata"));
    assert(expect("modules/Vormantown/Save/Slot0000Test.gsi","other module"));
    assert(expect("modules/Arcanum/Save/Current/live.sav","session"));
    assert(!exists("first-é/Arcanum/Slot0000Test.gsi"));
    tig_file_exit();
    puts("PASS: directory migration, module separation, UTF-8 paths, TIG reads/writes/list/archive/rename/delete, conflict protection, settings rollback, no-move and default restoration");
    return 0;
}
