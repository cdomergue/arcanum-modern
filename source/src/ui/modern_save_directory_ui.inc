/* Folder dialogs and file copies publish plain data; UI state and the active
 * filesystem mapping change only on the game thread. */
static struct {
    SDL_AtomicInt picker,alive,done;
    char* picked;
    char target[TIG_MAX_PATH];
    bool picker_failed,move;
    SDL_Thread* worker;
    ModernSaveDirectoryResult result;
} save_directory_job;

static void SDLCALL save_directory_picked(void* unused,const char* const* files,int filter)
{
    (void)unused;(void)filter;
    char* path=files && files[0]?SDL_strdup(files[0]):NULL;
    if(!SDL_GetAtomicInt(&save_directory_job.alive)){SDL_free(path);return;}
    save_directory_job.picked=path;
    save_directory_job.picker_failed=!files || (files[0] && !path);
    SDL_SetAtomicInt(&save_directory_job.picker,2);
}
static int SDLCALL save_directory_work(void* unused)
{
    (void)unused;
    save_directory_job.result=modern_save_directory_change(save_directory_job.target,save_directory_job.move);
    SDL_SetAtomicInt(&save_directory_job.done,1);return 0;
}
static void save_directory_cancel(void)
{
    if(save_directory_job.worker || SDL_GetAtomicInt(&save_directory_job.picker))return;
    if(save_directory_phase==1 || save_directory_phase==3)save_directory_phase=0;
    else save_directory_open=false;
    pending_action=-1;button_count=0;pressed_action=-1;click_captured=false;
    modern_pad_barrier(&gamepad);
}
static void save_directory_action(int action)
{
    if(save_directory_job.worker || SDL_GetAtomicInt(&save_directory_job.picker))return;
    if(action==454 || action==457){save_directory_cancel();return;}
    if(save_directory_phase==0 && action==452) {
        SDL_SetAtomicInt(&save_directory_job.alive,1);SDL_SetAtomicInt(&save_directory_job.picker,1);
        const char* initial=*modern_save_directory_get()?modern_save_directory_get():modern_save_directory_default();
        SDL_ShowOpenFolderDialog(save_directory_picked,NULL,window,initial,false);
    } else if(save_directory_phase==0 && action==453) {
        save_directory_job.target[0]=0;save_directory_phase=1;
    } else if(save_directory_phase==1 && (action==455 || action==456)) {
        save_directory_job.move=action==455;save_directory_phase=2;
        SDL_SetAtomicInt(&save_directory_job.done,0);
        save_directory_job.worker=SDL_CreateThread(save_directory_work,"Save directory",NULL);
        if(!save_directory_job.worker){save_directory_job.result=SAVE_DIRECTORY_IO_ERROR;save_directory_phase=3;}
    }
    button_count=0;pressed_action=-1;click_captured=false;modern_pad_barrier(&gamepad);
}
static void save_directory_tick(void)
{
    if(SDL_GetAtomicInt(&save_directory_job.picker)==2) {
        char* picked=save_directory_job.picked;save_directory_job.picked=NULL;
        SDL_SetAtomicInt(&save_directory_job.picker,0);
        if(save_directory_job.picker_failed){save_directory_job.result=SAVE_DIRECTORY_IO_ERROR;save_directory_phase=3;}
        else if(picked) {
            if(SDL_strlcpy(save_directory_job.target,picked,sizeof(save_directory_job.target))>=sizeof(save_directory_job.target)) {
                save_directory_job.result=SAVE_DIRECTORY_INVALID;save_directory_phase=3;
            } else save_directory_phase=1;
        }
        SDL_free(picked);button_count=0;modern_pad_barrier(&gamepad);
    }
    if(save_directory_job.worker && SDL_GetAtomicInt(&save_directory_job.done)) {
        SDL_WaitThread(save_directory_job.worker,NULL);save_directory_job.worker=NULL;
        modern_save_directory_init();save_directory_phase=3;button_count=0;
        thumbnail_index=-2;modern_pad_barrier(&gamepad);
    }
}
static const char* save_directory_status(void)
{
    switch(save_directory_job.result) {
    case SAVE_DIRECTORY_OK:return tr("Le dossier de sauvegarde a été changé.","The save directory has been changed.");
    case SAVE_DIRECTORY_UNCHANGED:return tr("Ce dossier est déjà utilisé.","This directory is already in use.");
    case SAVE_DIRECTORY_INVALID:return tr("Ce dossier ne peut pas être utilisé. Choisissez un dossier distinct, avec un chemin plus court.","This directory cannot be used. Choose a separate directory with a shorter path.");
    case SAVE_DIRECTORY_CONFLICT:return tr("Des sauvegardes portent déjà les mêmes noms dans ce dossier. Aucune n’a été remplacée. Choisissez un autre dossier ou changez de dossier sans déplacement.","Saves with the same names already exist in this directory. None were replaced. Choose another directory or change directories without moving saves.");
    case SAVE_DIRECTORY_CONFIG_ERROR:return tr("Impossible d’enregistrer ce réglage. Le dossier précédent reste utilisé et vos sauvegardes y sont conservées.","Could not store this setting. The previous directory remains active and your saves are preserved there.");
    case SAVE_DIRECTORY_ORIGINALS_RETAINED:return tr("Les sauvegardes sont disponibles dans le nouveau dossier. Certains fichiers d’origine n’ont pas pu être supprimés et ont été conservés.","Your saves are available in the new directory. Some original files could not be removed and were retained.");
    default:return tr("Impossible de terminer le changement de dossier. Vérifiez les droits d’accès et l’espace disponible. Les sauvegardes d’origine sont conservées.","Could not complete the directory change. Check access permissions and available space. Original saves are preserved.");
    }
}
static void save_directory_draw(void)
{
    button_count=0;button_overflow_hint[0]=0;
    fill((SDL_FRect){0,0,canvas_w,canvas_h},(SDL_Color){0,0,0,200});
    float w=fminf(1050,canvas_w-60),h=490,x=(canvas_w-w)/2,y=(canvas_h-h)/2;
    hud_panel((SDL_FRect){x,y,w,h});
    button_label(1,tr("Dossier des sauvegardes","Save directory"),(SDL_FRect){x+20,y+16,w-40,48},true,GOLD);
    const char* current=modern_save_directory_get();
    button_label(0,tr("Emplacement actuel","Current location"),(SDL_FRect){x+30,y+78,w-60,30},false,MUTED);
    menu_paragraph(*current?current:modern_save_directory_default(),(SDL_FRect){x+30,y+118,w-60,90},0,GOLD);
    bool waiting=save_directory_job.worker || SDL_GetAtomicInt(&save_directory_job.picker);
    if(save_directory_phase==0) {
        menu_paragraph(tr("Chaque campagne conserve ses sauvegardes dans un sous-dossier séparé. Vous pourrez choisir de déplacer les sauvegardes existantes.",
            "Each campaign keeps its saves in a separate subdirectory. You can choose to move existing saves."),(SDL_FRect){x+30,y+218,w-60,100},0,MUTED);
        float bw=(w-80)/3;
        menu_button((SDL_FRect){x+20,y+h-76,bw,50},452,tr("Choisir un dossier…","Choose directory…"),!waiting);
        menu_button((SDL_FRect){x+40+bw,y+h-76,bw,50},453,tr("Par défaut","Default location"),!waiting && *current);
        menu_button((SDL_FRect){x+60+2*bw,y+h-76,bw,50},454,menu_text(4003),!waiting);
    } else if(save_directory_phase==1) {
        button_label(0,tr("Nouvel emplacement","New location"),(SDL_FRect){x+30,y+204,w-60,30},false,MUTED);
        menu_paragraph(*save_directory_job.target?save_directory_job.target:modern_save_directory_default(),(SDL_FRect){x+30,y+244,w-60,75},0,GOLD);
        menu_paragraph(tr("Déplacer les sauvegardes existantes vers ce dossier ?","Move existing saves to this directory?"),(SDL_FRect){x+30,y+332,w-60,60},0,GOLD);
        float bw=(w-80)/3;
        menu_button((SDL_FRect){x+20,y+h-76,bw,50},455,tr("Déplacer les sauvegardes","Move saves"),true);
        menu_button((SDL_FRect){x+40+bw,y+h-76,bw,50},456,tr("Changer sans déplacer","Change without moving"),true);
        menu_button((SDL_FRect){x+60+2*bw,y+h-76,bw,50},457,menu_text(54),true);
    } else {
        menu_paragraph(save_directory_phase==2?tr("Vérification et changement du dossier en cours…","Checking and changing the save directory…"):save_directory_status(),
            (SDL_FRect){x+30,y+218,w-60,170},0,GOLD);
        if(!waiting)menu_button((SDL_FRect){x+w/2-150,y+h-76,300,50},454,menu_text(4003),true);
    }
}
static bool save_directory_event(SDL_Event* event)
{
    if(event->type==SDL_EVENT_KEY_DOWN || event->type==SDL_EVENT_KEY_UP) {
        if(event->type==SDL_EVENT_KEY_DOWN && !event->key.repeat) {
            SDL_Scancode key=event->key.scancode;
            if(key==SDL_SCANCODE_ESCAPE)save_directory_cancel();
            else if(key==SDL_SCANCODE_LEFT || key==SDL_SCANCODE_UP)pad_move_focus(-1,0);
            else if(key==SDL_SCANCODE_RIGHT || key==SDL_SCANCODE_DOWN || key==SDL_SCANCODE_TAB)pad_move_focus(1,0);
            else if(key==SDL_SCANCODE_RETURN)pad_activate_focus(false);
        }
        return true;
    }
    return event->type==SDL_EVENT_MOUSE_WHEEL || event->type==SDL_EVENT_TEXT_INPUT;
}
static void save_directory_shutdown(void)
{
    SDL_SetAtomicInt(&save_directory_job.alive,0);
    if(save_directory_job.worker){SDL_WaitThread(save_directory_job.worker,NULL);save_directory_job.worker=NULL;}
    if(SDL_GetAtomicInt(&save_directory_job.picker)==2){SDL_free(save_directory_job.picked);save_directory_job.picked=NULL;}
}
