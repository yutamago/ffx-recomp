// The saves of the Steam version (Game tab): two buttons, the saves from there onto the memory card and the card's saves to there. The game's own
// program does it (engine steam_saves.cpp, "--steam-import" and "--steam-export": it runs for a moment, with no window) and says what it did in
// one line of numbers; the words are here. A folder chosen by hand stays in launcher.ini ("steam_saves") and the quick menu (F1) uses it too.
static std::wstring steam_folder() {
    std::string raw;
    return ini_get_raw(read_text(launcher_ini()), "steam_saves", raw) && !raw.empty() && raw != "auto" ? from_utf8(raw) : std::wstring();
}
static void steam_env() {   // for the game and for the buttons: the two lists, and the folder chosen by hand
    const std::wstring list = g_dir + L"\\assets\\saves\\steam.txt", names = g_dir + L"\\assets\\saves\\saves.txt", folder = steam_folder();
    SetEnvironmentVariableW(L"PS2_STEAM_SAVES", exists(list) ? list.c_str() : nullptr);
    SetEnvironmentVariableW(L"PS2_SAVE_NAMES", exists(names) ? names.c_str() : nullptr);
    SetEnvironmentVariableW(L"PS2_STEAM_FOLDER", folder.empty() ? nullptr : folder.c_str());
}
static bool choose_steam_folder() {
    IFileOpenDialog *dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return false;
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dialog->SetTitle(T(L"The Steam version's saves (the folder with ffx_000)", L"Os saves da versão Steam (a pasta com ffx_000)"));
    std::wstring folder;
    if (SUCCEEDED(dialog->Show(g_win))) {
        IShellItem *item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) folder = path, CoTaskMemFree(path);
            item->Release();
        }
    }
    dialog->Release();
    if (!folder.empty()) write_text(launcher_ini(), ini_set(read_text(launcher_ini()), "steam_saves", "steam_saves = " + to_utf8(folder)));
    return !folder.empty();
}
static std::map<std::string, int> steam_run(bool import) {   // the numbers of its answer; empty: it did not answer
    steam_env();
    make_dirs(saves_dir());
    std::map<std::string, int> out;
    Proc p;
    if (!start_proc(p, game_program(), (import ? L"--steam-import --memcard " : L"--steam-export --memcard ") + q(saves_dir() + L"\\ffx.ps2"), {}, false)) return out;
    const ULONGLONG until = GetTickCount64() + 60000;
    while (!drain(p) && GetTickCount64() < until) Sleep(10);
    if (WaitForSingleObject(p.process, 2000) != WAIT_OBJECT_0) TerminateProcess(p.process, 1);
    CloseHandle(p.process), CloseHandle(p.out);
    make_dirs(saves_dir() + L"\\logs");
    write_text(saves_dir() + L"\\logs\\steam_saves.log", p.text);
    size_t at = p.text.rfind("steam done ");
    const bool done = at != std::string::npos;
    if (!done && (at = p.text.rfind("steam failed ")) == std::string::npos) return out;
    out["done"] = done;
    char name[32];
    int value = 0, n = 0;
    for (const char *s = p.text.c_str() + at + (done ? 11 : 13); std::sscanf(s, "%31s %d%n", name, &value, &n) == 2; s += n) {
        out[name] = value;
        if (s[n] != ' ') break;   // (the end of the line)
    }
    return out;
}
static void steam_saves(bool import) {
    const auto say = [](const std::wstring &text, UINT kind) { return MessageBoxW(g_win, text.c_str(), L"FFX Recomp", kind); };
    if (!import && say(T(L"Your memory card's saves go to the Steam version. What they are written over is copied first.\n\nClose the Steam game before you go on.",
                         L"Os saves do teu cartão de memória vão para a versão Steam. O que for substituído é copiado antes.\n\nFecha o jogo da Steam antes de continuar."), MB_OKCANCEL | MB_ICONINFORMATION) != IDOK) return;
    std::map<std::string, int> r = exists(game_program()) ? steam_run(import) : std::map<std::string, int>();
    if (!r.empty() && r["no_folder"]) {
        if (say(T(L"The Steam version's saves were not found on this PC.\n\nDo you want to choose their folder?", L"Os saves da versão Steam não foram encontrados neste PC.\n\nQueres escolher a pasta?"), MB_YESNO | MB_ICONQUESTION) != IDYES || !choose_steam_folder()) return;
        r = steam_run(import);
    }
    if (r.empty()) {
        say(T(L"The game has to be built first: press Play once, then come back here.", L"Primeiro é preciso construir o jogo: carrega em Jogar uma vez e volta aqui."), MB_ICONINFORMATION);
        return;
    }
    if (!r["done"]) {
        say(std::wstring(T(L"That did not work. Is the game running? Then use its quick menu (F1).\n\nWhat went wrong is in:\n", L"Não funcionou. O jogo está aberto? Então usa o menu rápido (F1).\n\nO que falhou está em:\n")) + saves_dir() + L"\\logs\\steam_saves.log", MB_ICONWARNING);
        return;
    }
    wchar_t line[400];
    std::wstring text;
    if (r["added"] + r["updated"]) std::swprintf(line, 400, T(L"%d new, %d brought up to date.", L"%d novos, %d atualizados."), r["added"], r["updated"]), text = line;
    else text = T(L"Nothing new to bring over.", L"Nada de novo para passar.");
    if (r["kept_both"]) std::swprintf(line, 400, T(L"%d had gone on in both games: both were kept.", L"%d tinham continuado nos dois jogos: ficaram os dois."), r["kept_both"]), text += std::wstring(L"\n") + line;
    if (r["damaged"] + r["full"]) std::swprintf(line, 400, T(L"%d left out (damaged, or no room).", L"%d de fora (danificados, ou sem espaço)."), r["damaged"] + r["full"]), text += std::wstring(L"\n") + line;
    if (import && r["added"] + r["updated"]) text += std::wstring(L"\n\n") + T(L"Load them in the game's own menu.", L"Carrega-os no menu do jogo.");
    say(text, MB_ICONINFORMATION);
}
