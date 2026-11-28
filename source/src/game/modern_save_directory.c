#include "game/modern_save_directory.h"
#include "game/gamelib.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <tig/compat.h>
#include <string.h>
#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

/* Keep Current local: serialized map paths and the live session refer to it.
 * Completed slots and their recovery data share the configurable location. */
static char save_root[TIG_MAX_PATH],game_root[TIG_MAX_PATH],default_root[TIG_MAX_PATH];
static char preference[TIG_MAX_PATH];
static bool parents(const char* path);
static bool writable_directory(const char* directory);

static bool join(char* out,const char* root,const char* tail)
{
    return SDL_snprintf(out,TIG_MAX_PATH,"%s/%s",root,tail)<TIG_MAX_PATH;
}
static bool component(const char* s)
{
    if(!s || !*s || !strcmp(s,".") || !strcmp(s,".."))return false;
    return !strpbrk(s,"/\\:*?\"<>|\r\n");
}
static void slashes(char* s)
{
    for(char* p=s;*p;p++)if(*p=='\\')*p='/';
    size_t n=strlen(s);while(n>1 && s[n-1]=='/')s[--n]=0;
}
static bool same(const char* a,const char* b)
{
#ifdef _WIN32
    return !SDL_strcasecmp(a,b);
#else
    return !strcmp(a,b);
#endif
}
static bool within(const char* child,const char* parent)
{
    size_t n=strlen(parent);
#ifdef _WIN32
    return !SDL_strncasecmp(child,parent,n) && (!child[n] || child[n]=='/');
#else
    return !strncmp(child,parent,n) && (!child[n] || child[n]=='/');
#endif
}
static bool canonical(const char* in,char out[TIG_MAX_PATH])
{
#ifdef _WIN32
    wchar_t* wide=(wchar_t*)SDL_iconv_string("WCHAR_T","UTF-8",in,strlen(in)+1);
    if(!wide)return false;
    HANDLE handle=CreateFileW(wide,0,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,NULL);
    SDL_free(wide);if(handle==INVALID_HANDLE_VALUE)return false;
    wchar_t resolved[1024];DWORD n=GetFinalPathNameByHandleW(handle,resolved,1024,FILE_NAME_NORMALIZED);
    CloseHandle(handle);if(!n || n>=1024)return false;
    char* text=SDL_iconv_string("UTF-8","WCHAR_T",(char*)resolved,(n+1)*sizeof(wchar_t));
    if(!text)return false;
    const char* path=text;
    char unc[1024];
    if(!strncmp(text,"\\\\?\\UNC\\",8)){SDL_snprintf(unc,sizeof(unc),"//%s",text+8);path=unc;}
    else if(!strncmp(text,"\\\\?\\",4))path=text+4;
    bool ok=SDL_strlcpy(out,path,TIG_MAX_PATH)<TIG_MAX_PATH;SDL_free(text);
#else
    char* resolved=realpath(in,NULL);if(!resolved)return false;
    bool ok=SDL_strlcpy(out,resolved,TIG_MAX_PATH)<TIG_MAX_PATH;free(resolved);
#endif
    if(ok)slashes(out);return ok;
}
static bool regular_path(const char* path)
{
    /* Never traverse a link/junction when copying or removing save files. */
#ifdef _WIN32
    wchar_t* wide=(wchar_t*)SDL_iconv_string("WCHAR_T","UTF-8",path,strlen(path)+1);
    if(!wide)return false;DWORD flags=GetFileAttributesW(wide);SDL_free(wide);
    return flags!=INVALID_FILE_ATTRIBUTES && !(flags&FILE_ATTRIBUTE_REPARSE_POINT);
#else
    struct stat info;return lstat(path,&info)==0 && !S_ISLNK(info.st_mode);
#endif
}
static void log_result(const char* event,int result)
{
    char dir[TIG_MAX_PATH],path[TIG_MAX_PATH],old[TIG_MAX_PATH];
    if(!join(dir,game_root,"ArcanumModern") || !SDL_CreateDirectory(dir)
        || !join(path,dir,"save-directory.log") || !join(old,dir,"save-directory.previous.log"))return;
    SDL_PathInfo info;
    if(SDL_GetPathInfo(path,&info) && info.size>1024*1024)SDL_RenamePath(path,old);
    SDL_IOStream* file=SDL_IOFromFile(path,"ab");if(!file)return;
    char line[128];int n=SDL_snprintf(line,sizeof(line),"ticks_ms=%llu event=%s result=%d\n",(unsigned long long)SDL_GetTicks(),event,result);
    SDL_WriteIO(file,line,n);SDL_CloseIO(file);
}

bool modern_save_directory_resolve(const char* path,char* out,size_t capacity)
{
    if(!*save_root)return SDL_strlcpy(out,path,capacity)<capacity;
    char input[TIG_MAX_PATH];if(SDL_strlcpy(input,path,sizeof(input))>=sizeof(input))return false;
    slashes(input);
    const char* p=input;while(p[0]=='.' && p[1]=='/')p+=2;
    if(within(p,game_root) && p[strlen(game_root)]=='/')p+=strlen(game_root)+1;
    if(!SDL_strcasecmp(p,"save/Current") || !SDL_strncasecmp(p,"save/Current/",13))
        return SDL_strlcpy(out,path,capacity)<capacity;
    char module[128];const char* tail=NULL;
    if(!SDL_strncasecmp(p,"save/",5) || !SDL_strcasecmp(p,"save")) {
        const char* current=gamelib_current_module_name_get();
        if(!current || !*current)current=gamelib_default_module_name_get();
        if(!current || SDL_strlcpy(module,current,sizeof(module))>=sizeof(module))return false;
        tail=p+4;if(*tail)tail++;
    } else if(!SDL_strncasecmp(p,"modules/",8)) {
        p+=8;const char* end=strchr(p,'/');
        if(end && end-p<sizeof(module) && (!SDL_strncasecmp(end+1,"save/",5) || !SDL_strcasecmp(end+1,"save"))) {
            memcpy(module,p,end-p);module[end-p]=0;tail=end+5;if(*tail)tail++;
        }
    }
    if(!tail || !SDL_strcasecmp(tail,"Current") || !SDL_strncasecmp(tail,"Current/",8))
        return SDL_strlcpy(out,path,capacity)<capacity;
    if(!component(module))return false;
    /* Generated engine paths are trusted, but never let a relative segment
     * escape the selected module directory. Wildcards remain valid for lists. */
    if(!strcmp(tail,"..") || !strncmp(tail,"../",3) || strstr(tail,"/../"))return false;
    return SDL_snprintf(out,capacity,"%s/%s%s%s",save_root,module,*tail?"/":"",tail)<capacity;
}

void modern_save_directory_init(void)
{
    if(!*game_root) {
        char* cwd=SDL_GetCurrentDirectory();if(!cwd)return;
        bool ok=canonical(cwd,game_root);SDL_free(cwd);if(!ok)return;
        if(!join(default_root,game_root,"modules") || !join(preference,game_root,"modern-ui/save-directory.txt"))return;
        /* Respect the installed directory's spelling on case-sensitive hosts. */
        compat_resolve_path(default_root);
    }
    save_root[0]=0;
    SDL_IOStream* file=SDL_IOFromFile(preference,"rb");
    if(file) {
        Sint64 size=SDL_GetIOSize(file);
        if(size>=0 && size<sizeof(save_root) && SDL_ReadIO(file,save_root,(size_t)size)==(size_t)size)save_root[size]=0;
        else log_result("invalid-preference",SAVE_DIRECTORY_CONFIG_ERROR);
        SDL_CloseIO(file);slashes(save_root);
    }
    tig_file_set_path_redirector(modern_save_directory_resolve);
}
const char* modern_save_directory_get(void){return save_root;}
const char* modern_save_directory_default(void){return default_root;}

bool modern_save_directory_prepare(const char* module)
{
    char path[TIG_MAX_PATH],child[TIG_MAX_PATH];
    return !*save_root || (component(module) && join(path,save_root,module)
        && join(child,path,".probe") && parents(child) && writable_directory(path));
}

typedef struct SaveMoveFile {char source[TIG_MAX_PATH],target[TIG_MAX_PATH],stage[TIG_MAX_PATH];bool published;struct SaveMoveFile* next;} SaveMoveFile;
typedef struct MoveModule {char source[TIG_MAX_PATH],target[TIG_MAX_PATH],stage[TIG_MAX_PATH];bool published;struct MoveModule* next;} MoveModule;
typedef struct MovePlan {SaveMoveFile* files;MoveModule* modules;unsigned count;} MovePlan;

static bool equal_files(const char* a,const char* b)
{
    SDL_IOStream* left=SDL_IOFromFile(a,"rb"),*right=SDL_IOFromFile(b,"rb");
    bool ok=left && right && SDL_GetIOSize(left)>=0 && SDL_GetIOSize(left)==SDL_GetIOSize(right);
    char x[32768],y[32768];
    while(ok) {
        size_t n=SDL_ReadIO(left,x,sizeof(x)),m=SDL_ReadIO(right,y,sizeof(y));
        if(n!=m || memcmp(x,y,n)){ok=false;break;}
        if(!n){ok=SDL_GetIOStatus(left)==SDL_IO_STATUS_EOF && SDL_GetIOStatus(right)==SDL_IO_STATUS_EOF;break;}
    }
    if(left)SDL_CloseIO(left);if(right)SDL_CloseIO(right);return ok;
}
static bool collect(MovePlan* plan,const char* source,const char* target,unsigned depth)
{
    if(depth>32 || !regular_path(source))return false;
    int count;char** entries=SDL_GlobDirectory(source,"*",0,&count);if(!entries)return false;
    bool ok=true;
    for(int i=0;i<count && ok;i++) {
        if(!depth && !SDL_strcasecmp(entries[i],"Current"))continue;
        char a[TIG_MAX_PATH],b[TIG_MAX_PATH];SDL_PathInfo info;
        if(!component(entries[i]) || !join(a,source,entries[i]) || !join(b,target,entries[i])
            || !regular_path(a) || !SDL_GetPathInfo(a,&info)){ok=false;break;}
        if(info.type==SDL_PATHTYPE_DIRECTORY)ok=collect(plan,a,b,depth+1);
        else if(info.type==SDL_PATHTYPE_FILE && plan->count<100000) {
            SaveMoveFile* f=SDL_calloc(1,sizeof(*f));if(!f){ok=false;break;}
            SDL_strlcpy(f->source,a,sizeof(f->source));SDL_strlcpy(f->target,b,sizeof(f->target));
            f->next=plan->files;plan->files=f;plan->count++;
        } else ok=false;
    }
    SDL_free(entries);return ok;
}
static bool parents(const char* path)
{
    char parent[TIG_MAX_PATH];SDL_strlcpy(parent,path,sizeof(parent));char* end=strrchr(parent,'/');
    if(!end)return false;*end=0;
    for(char* p=parent+1;*p;p++)if(*p=='/') {
        *p=0;SDL_PathInfo info;
        bool safe=!SDL_GetPathInfo(parent,&info) || (info.type==SDL_PATHTYPE_DIRECTORY && regular_path(parent));
        *p='/';if(!safe)return false;
    }
    SDL_PathInfo info;
    if(SDL_GetPathInfo(parent,&info) && (info.type!=SDL_PATHTYPE_DIRECTORY || !regular_path(parent)))return false;
    return SDL_CreateDirectory(parent);
}
/* Exclusive creation also closes the race between conflict checking and
 * publication. A concurrent writer's save can never be overwritten. */
static bool publish(const char* source,const char* destination)
{
    SDL_IOStream* in=SDL_IOFromFile(source,"rb");if(!in)return false;
#ifdef _WIN32
    wchar_t* wide=(wchar_t*)SDL_iconv_string("WCHAR_T","UTF-8",destination,strlen(destination)+1);
    HANDLE out=wide?CreateFileW(wide,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL):INVALID_HANDLE_VALUE;
    SDL_free(wide);if(out==INVALID_HANDLE_VALUE){SDL_CloseIO(in);return false;}
#else
    FILE* out=fopen(destination,"wbx");if(!out){SDL_CloseIO(in);return false;}
#endif
    char buffer[32768];bool ok=true;size_t n;
    while((n=SDL_ReadIO(in,buffer,sizeof(buffer)))!=0) {
#ifdef _WIN32
        DWORD written;ok=WriteFile(out,buffer,(DWORD)n,&written,NULL) && written==n;
#else
        ok=fwrite(buffer,1,n,out)==n;
#endif
        if(!ok)break;
    }
    ok=ok && SDL_GetIOStatus(in)==SDL_IO_STATUS_EOF;SDL_CloseIO(in);
#ifdef _WIN32
    if(!FlushFileBuffers(out))ok=false;CloseHandle(out);
#else
    if(fflush(out)!=0 || fsync(fileno(out))!=0)ok=false;if(fclose(out)!=0)ok=false;
#endif
    if(!ok)SDL_RemovePath(destination);return ok;
}
static bool write_preference(const char* root)
{
    char temp[TIG_MAX_PATH];if(SDL_snprintf(temp,sizeof(temp),"%s.tmp",preference)>=sizeof(temp) || !parents(preference))return false;
    SDL_IOStream* f=SDL_IOFromFile(temp,"wb");if(!f)return false;
    bool ok=SDL_WriteIO(f,root,strlen(root))==strlen(root);
    if(!SDL_CloseIO(f))ok=false;
    if(ok)ok=SDL_RenamePath(temp,preference);
    if(!ok)SDL_RemovePath(temp);return ok;
}
static bool writable_directory(const char* directory)
{
    char probe[TIG_MAX_PATH];
    if(SDL_snprintf(probe,sizeof(probe),"%s/.renaissance-write-%llu",directory,(unsigned long long)SDL_GetTicksNS())>=sizeof(probe))return false;
    SDL_IOStream* io=SDL_IOFromFile(probe,"wb");if(!io)return false;
    bool ok=SDL_WriteIO(io,"ok",2)==2;if(!SDL_CloseIO(io))ok=false;
    if(!SDL_RemovePath(probe))ok=false;return ok;
}

ModernSaveDirectoryResult modern_save_directory_change(const char* directory,bool move)
{
    char target_root[TIG_MAX_PATH]="",source_root[TIG_MAX_PATH];
    ModernSaveDirectoryResult result=SAVE_DIRECTORY_IO_ERROR;MovePlan plan={0};
    if(!directory || strpbrk(directory,"\r\n"))return SAVE_DIRECTORY_INVALID;
    if(*directory) {
        SDL_PathInfo info;
        if(!canonical(directory,target_root) || !SDL_GetPathInfo(target_root,&info) || info.type!=SDL_PATHTYPE_DIRECTORY
            || strlen(target_root)>TIG_MAX_PATH-100)return SAVE_DIRECTORY_INVALID;
        if(within(target_root,default_root) || within(default_root,target_root))return SAVE_DIRECTORY_INVALID;
    }
    if(same(target_root,save_root))return SAVE_DIRECTORY_UNCHANGED;
    SDL_strlcpy(source_root,*save_root?save_root:default_root,sizeof(source_root));
    const char* destination=*target_root?target_root:default_root;
    if(*save_root && (within(destination,source_root) || within(source_root,destination)))return SAVE_DIRECTORY_INVALID;
    /* A write probe catches unavailable/read-only destinations before any
     * setting changes, including changes without migration. */
    if(!writable_directory(destination))return SAVE_DIRECTORY_IO_ERROR;
    log_result("change-begin",move);
    if(move) {
        int count;char** modules=SDL_GlobDirectory(source_root,"*",0,&count);
        if(!modules)goto done;
        bool planned=true;
        for(int i=0;i<count;i++) {
            char src[TIG_MAX_PATH],dst[TIG_MAX_PATH],base[TIG_MAX_PATH];SDL_PathInfo info;
            if(!component(modules[i]) || modules[i][0]=='.' || !join(base,source_root,modules[i]))continue;
            if(!SDL_GetPathInfo(base,&info) || info.type!=SDL_PATHTYPE_DIRECTORY)continue;
            if(!regular_path(base)){result=SAVE_DIRECTORY_INVALID;planned=false;break;}
            if(*save_root) {
                char known[TIG_MAX_PATH],archive[TIG_MAX_PATH];SDL_PathInfo known_info;
                if(!join(known,default_root,modules[i]) || SDL_snprintf(archive,sizeof(archive),"%s.dat",known)>=sizeof(archive)){planned=false;break;}
                if(!SDL_GetPathInfo(known,&known_info) && !SDL_GetPathInfo(archive,&known_info))continue;
            }
            if(*save_root)SDL_strlcpy(src,base,sizeof(src));
            else {if(!join(src,base,"Save")){planned=false;break;}compat_resolve_path(src);}
            if(!SDL_GetPathInfo(src,&info))continue;
            if(info.type!=SDL_PATHTYPE_DIRECTORY || !join(base,destination,modules[i])){result=SAVE_DIRECTORY_INVALID;planned=false;break;}
            if(*target_root)SDL_strlcpy(dst,base,sizeof(dst));else if(!join(dst,base,"Save")){planned=false;break;}
            compat_resolve_path(dst);
            unsigned before=plan.count;
            if(!collect(&plan,src,dst,0)){result=SAVE_DIRECTORY_INVALID;planned=false;break;}
            if(before==plan.count)continue;
            MoveModule* m=SDL_calloc(1,sizeof(*m));if(!m){planned=false;break;}
            SDL_strlcpy(m->source,src,sizeof(m->source));SDL_strlcpy(m->target,dst,sizeof(m->target));
            if(SDL_snprintf(m->stage,sizeof(m->stage),"%s/.renaissance-move-%llu-%d",destination,(unsigned long long)SDL_GetTicksNS(),i)>=sizeof(m->stage)){SDL_free(m);planned=false;break;}
            m->next=plan.modules;plan.modules=m;
        }
        SDL_free(modules);if(!planned)goto done;
        for(SaveMoveFile* f=plan.files;f;f=f->next) {
            SDL_PathInfo info;if(SDL_GetPathInfo(f->target,&info)){result=SAVE_DIRECTORY_CONFLICT;goto done;}
        }
        for(SaveMoveFile* f=plan.files;f;f=f->next) {
            MoveModule* m=plan.modules;while(m && !within(f->source,m->source))m=m->next;
            if(!m || !join(f->stage,m->stage,f->source+strlen(m->source)+1) || !parents(f->stage)
                || !SDL_CopyFile(f->source,f->stage) || !equal_files(f->source,f->stage)){result=SAVE_DIRECTORY_IO_ERROR;goto done;}
        }
        for(int metadata=0;metadata<2;metadata++)for(SaveMoveFile* f=plan.files;f;f=f->next) {
            const char* ext=strrchr(f->target,'.');bool gsi=ext && !SDL_strcasecmp(ext,".gsi");
            if(gsi!=(metadata!=0))continue;
            if(!parents(f->target) || !publish(f->stage,f->target)){result=SAVE_DIRECTORY_IO_ERROR;goto done;}
            f->published=true;
        }
    }
    /* The current campaign must be writable immediately, even when no saves
     * were moved. Future campaign loads prepare their own subdirectory. */
    if(*target_root) {
        char folder[TIG_MAX_PATH],child[TIG_MAX_PATH];const char* module=gamelib_current_module_name_get();
        if(module && *module && (!component(module) || !join(folder,target_root,module)
            || !join(child,folder,".probe") || !parents(child) || !writable_directory(folder)))goto done;
    }
    for(SaveMoveFile* f=plan.files;f;f=f->next)if(!equal_files(f->source,f->stage) || !equal_files(f->target,f->stage))goto done;
    if(!write_preference(target_root)){result=SAVE_DIRECTORY_CONFIG_ERROR;goto done;}
    result=SAVE_DIRECTORY_OK;
    if(move)for(SaveMoveFile* f=plan.files;f;f=f->next) {
        /* Commit first. A crash can leave duplicate originals, never a missing
         * active save. Do not delete a source changed while copying. */
        if(!regular_path(f->source) || !equal_files(f->source,f->target) || !SDL_RemovePath(f->source))result=SAVE_DIRECTORY_ORIGINALS_RETAINED;
    }
done:
    while(plan.files){
        SaveMoveFile* f=plan.files;plan.files=f->next;
        if(result!=SAVE_DIRECTORY_OK && result!=SAVE_DIRECTORY_ORIGINALS_RETAINED && f->published
            && equal_files(f->stage,f->target))SDL_RemovePath(f->target);
        if(*f->stage) {
            SDL_RemovePath(f->stage);
            char* end=strrchr(f->stage,'/');
            while(end){*end=0;bool stage=false;for(MoveModule* m=plan.modules;m;m=m->next)if(within(f->stage,m->stage))stage=true;
                if(!stage)break;SDL_RemovePath(f->stage);end=strrchr(f->stage,'/');}
        }
        SDL_free(f);
    }
    while(plan.modules){MoveModule* m=plan.modules;plan.modules=m->next;SDL_free(m);}
    log_result("change-end",result);return result;
}
