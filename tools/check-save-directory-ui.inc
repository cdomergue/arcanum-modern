/* The surrounding capture harness requires a marked isolated installation. */
static void check_save_directory_wait(void)
{
    Uint64 deadline=SDL_GetTicks()+30000;
    while(save_directory_job.worker && SDL_GetTicks()<deadline){SDL_Delay(10);check_pad_frame(NULL);}
    assert(!save_directory_job.worker && save_directory_phase==3);
    if(save_directory_job.result!=SAVE_DIRECTORY_OK)fprintf(stderr,"Directory result %d: %s\n",save_directory_job.result,SDL_GetError());
    assert(save_directory_job.result==SAVE_DIRECTORY_OK);
}
static void check_save_directory_choose(const char* path)
{
    /* Inject the native picker's result, not a fake filesystem operation. */
    const char* files[]={path,NULL};
    SDL_SetAtomicInt(&save_directory_job.alive,1);SDL_SetAtomicInt(&save_directory_job.picker,1);
    save_directory_picked(NULL,files,0);check_pad_frame(NULL);assert(save_directory_phase==1);
}
static void check_save_directory_ui(void)
{
    assert(!*modern_save_directory_get());
    char first[TIG_MAX_PATH],second[TIG_MAX_PATH];
    SDL_snprintf(first,sizeof(first),"save-dir-check-%llu-a",(unsigned long long)SDL_GetTicksNS());
    SDL_snprintf(second,sizeof(second),"save-dir-check-%llu-b",(unsigned long long)SDL_GetTicksNS());
    assert(SDL_CreateDirectory(first) && SDL_CreateDirectory(second));
    mainmenu_ui_window_type_set(MM_WINDOW_OPTIONS);mainmenu_ui_open();check_pad_frame(NULL);
    check_pad_focus_action(406);check_pad_tap(SDL_GAMEPAD_BUTTON_SOUTH);
    check_pad_focus_action(447);check_pad_tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    assert(pad_focus_nodes[pad_focus_index].action==448);
    check_pad_frame("save-directory-options-1280x800");
    check_pad_tap(SDL_GAMEPAD_BUTTON_SOUTH);assert(save_directory_open);
    check_pad_frame("save-directory-current-1280x800");
    check_save_directory_choose(first);check_pad_frame("save-directory-confirm-1280x800");
    check_pad_tap(SDL_GAMEPAD_BUTTON_EAST);assert(save_directory_open && save_directory_phase==0 && !*modern_save_directory_get());
    check_save_directory_choose(first);
    check_pad_focus_action(455);check_pad_tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);assert(pad_focus_nodes[pad_focus_index].action==456);
    check_pad_tap(SDL_GAMEPAD_BUTTON_SOUTH);check_save_directory_wait();
    assert(*modern_save_directory_get());
    check_pad_frame("save-directory-success-1280x800");
    check_pad_tap(SDL_GAMEPAD_BUTTON_EAST);check_pad_tap(SDL_GAMEPAD_BUTTON_EAST);assert(!save_directory_open);
    mainmenu_ui_close(false);check_pad_frame(NULL);
    assert(gamelib_save("SlotSD00","Directory test"));
    GameSaveInfo info={0};assert(gamelib_saveinfo_load("SlotSD00Directory test",&info));gamelib_saveinfo_exit(&info);
    GameSaveList saves;gamelib_savelist_create(&saves);bool found=false;
    for(unsigned i=0;i<saves.count;i++)if(!strcmp(saves.names[i],"SlotSD00Directory test"))found=true;
    gamelib_savelist_destroy(&saves);assert(found);
    assert(gamelib_load("SlotSD00"));check_pad_frame(NULL);
    mainmenu_ui_window_type_set(MM_WINDOW_OPTIONS);mainmenu_ui_open();check_pad_frame(NULL);
    check_pad_focus_action(406);check_pad_tap(SDL_GAMEPAD_BUTTON_SOUTH);
    check_pad_focus_action(448);check_pad_tap(SDL_GAMEPAD_BUTTON_SOUTH);assert(save_directory_open);
    check_save_directory_choose(second);
    assert(SDL_SetWindowSize(window,800,600));text_scale=150;check_pad_frame("save-directory-confirm-800x600-150");
    assert(SDL_SetWindowSize(window,1280,800));text_scale=100;check_pad_frame(NULL);
    check_pad_focus_action(455);check_pad_tap(SDL_GAMEPAD_BUTTON_SOUTH);check_save_directory_wait();
    check_pad_tap(SDL_GAMEPAD_BUTTON_EAST);check_pad_tap(SDL_GAMEPAD_BUTTON_EAST);mainmenu_ui_close(false);check_pad_frame(NULL);
    assert(gamelib_load("SlotSD00"));
    assert(gamelib_delete("SlotSD00Directory test"));
    assert(modern_save_directory_change("",false)==SAVE_DIRECTORY_OK);modern_save_directory_init();
    assert(!*modern_save_directory_get());
    puts("PASS: save directory options with gamepad, cancellation, live change, actual native save/load/thumbnail/list, migration and reload");
}
