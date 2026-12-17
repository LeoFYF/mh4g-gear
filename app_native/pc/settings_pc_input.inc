// MH4U for PC: the settings' rows and guides only the PC has (settings_panel.cpp includes this in its namespace, after
// Controls > Keyboard and mouse's own rows; Android never builds it). The mouse's camera turned the other way, the list
// of the controls (pc/pc_input.cpp), the controller's buttons in the menu's guides in its own look ([Controls]
// ButtonIcons), the help of the PC's own keybinds (controls.h BIND_HELP..), and the guides at the menu's foot for the
// keyboard and the mouse as for a controller.

bool picker_removable();

// ---- Controls > Keyboard and mouse: the mouse's camera, the list of the controls
void pc_mouse_rows(std::vector<Row>& r) {
    auto add = [&r](const char* id, const char* en, const char* es, bool* value, const char* key, const char* help_en,
                    const char* help_es) {
        Row row;
        row.id = id, row.title = en_es(en, es), row.key = key;
        row.value = tr(*value ? "On" : "Off");
        row.toggle = *value ? 1 : 0;
        row.adjust = [value](int d) { *value = d > 0; };
        row.activate = [value]() { *value = !*value; };
        row.help = en_es(help_en, help_es);
        r.push_back(std::move(row));
    };
    add("mouse.invx", "Invert the mouse across", "Invertir el ratón a los lados", &s.draft.mouse_inv_x, "InvertX",
        "The mouse turns the camera the other way to the sides.", "El ratón gira la cámara al revés hacia los lados.");
    add("mouse.invy", "Invert the mouse up and down", "Invertir el ratón arriba y abajo", &s.draft.mouse_inv_y, "InvertY",
        "Moving the mouse up turns the camera down, as in a flight game.",
        "Mover el ratón hacia arriba baja la cámara, como en un juego de aviones.");
    {
        const std::vector<std::string> names = {en_es("Hunt", "Cacería"), en_es("Click", "Clic")};
        Row row;
        row.id = "mouse.capture", row.title = en_es("Mouse capture", "Captura del ratón"), row.key = "Capture";
        const int sel = std::clamp(s.draft.mouse_capture, 0, 1);
        row.value = names[sel];
        row.adjust = [sel](int) { s.draft.mouse_capture = (sel + 1) % 2; };
        row.help = en_es("Hunt: the mouse is captured by itself, only while you play the hunter in a quest, and let go in "
                         "menus, cutscenes and towns. Click: a left click on the game's picture captures it. Either way, Esc "
                         "or the Free mouse key lets it go, and a click on the picture takes it again.",
                         "Cacería: el ratón se captura solo, únicamente mientras juegas al cazador en una misión, y se suelta "
                         "en menús, escenas y pueblos. Clic: un clic izquierdo sobre la imagen del juego lo captura. En ambos, "
                         "Esc o la tecla de Liberar ratón lo suelta, y un clic sobre la imagen lo captura otra vez.");
        Row copy = row;
        row.menu = true;
        row.activate = [copy, names, sel]() { choices(copy, names, sel, [](int v) { s.draft.mouse_capture = v; }); };
        r.push_back(std::move(row));
    }
    {
        const std::vector<std::string> names = {en_es("Hunter", "Cazador"), en_es("System", "Sistema")};
        Row row;
        row.id = "mouse.cursor", row.title = en_es("Cursor style", "Estilo del cursor"), row.key = "CursorStyle";
        const int sel = std::clamp(s.draft.cursor_style, 0, 1);
        row.value = names[sel];
        row.adjust = [sel](int) { s.draft.cursor_style = (sel + 1) % 2; };
        row.help = en_es("Hunter: the game's own pointer, a blade's tip in leather and gold (it darkens and brightens while a "
                         "button is held). System: Windows' arrow.",
                         "Cazador: el puntero propio del juego, la punta de una hoja en cuero y oro (cambia mientras se "
                         "mantiene un botón). Sistema: la flecha de Windows.");
        Row copy = row;
        row.menu = true;
        row.activate = [copy, names, sel]() { choices(copy, names, sel, [](int v) { s.draft.cursor_style = v; }); };
        r.push_back(std::move(row));
    }
    add("mouse.menu", "Menu mouse", "Ratón en los menús", &s.draft.menu_mouse, "MenuMouse",
        "In the game's menus the pointer stays free (also on the title, the save choice and the character's creation): the wheel is L / R (pages and tabs; Left / Right in a grid, F6 changes it for a list), a left click confirms (A) and a right "
        "click goes back (B). A left click on the touch screen is still a tap there.",
        "En los menús del juego el puntero queda libre (también en el título, la elección de partida y la creación del personaje): la rueda es L / R (páginas y pestañas; Izquierda / Derecha en una cuadrícula, F6 la cambia para una lista), un clic izquierdo confirma (A) y un clic "
        "derecho vuelve atrás (B). Un clic izquierdo en la pantalla táctil sigue siendo un toque ahí.");
    add("mouse.fastcursor", "Fast menu cursor", "Cursor rápido en los menús", &s.draft.fast_menu_cursor, "FastMenuCursor",
        "With the menu mouse, the game's cursor jumps to the entry under the pointer at once instead of stepping there. "
        "Each list learns how the first time you move through it (a few steps with the keys or the pointer); a list where "
        "it does not work goes on stepping.",
        "Con el ratón en los menús, el cursor del juego salta al instante a la opción bajo el puntero en lugar de avanzar "
        "paso a paso. Cada lista lo aprende la primera vez que la recorres (unos pasos con las teclas o el puntero); una "
        "lista donde no funciona sigue avanzando paso a paso.");
    add("mouse.aim", "Mouse aim (bow, bowguns)", "Puntería con el ratón (arco, ballestas)", &s.draft.mouse_aim, "MouseAim",
        "On: drawing a bow, the hunter faces the view and the arrow flies where the camera looks, up and down too; the "
        "bowguns' aim turns with the mouse. Off: the game's own aim, as it comes.",
        "Activada: al tensar el arco, el cazador mira hacia la vista y la flecha va hacia donde mira la cámara, también "
        "arriba y abajo; la mira de las ballestas gira con el ratón. Desactivada: la puntería propia del juego.");
    {
        const std::vector<std::string> names = {en_es("Off", "Desactivada"), en_es("Short (0.4 s)", "Corta (0,4 s)"),
                                                en_es("Normal (0.6 s)", "Normal (0,6 s)"), en_es("Long (0.9 s)", "Larga (0,9 s)"),
                                                en_es("Longest (1.2 s)", "Máxima (1,2 s)")};
        Row row;
        row.id = "pad.preinput", row.title = en_es("Pre-input in hunts", "Preentrada en las cacerías"), row.key = "PreInput";
        const int sel = std::clamp(s.draft.pre_input, 0, 4);
        row.value = names[sel];
        row.adjust = [sel](int d) { s.draft.pre_input = (sel + d + 5) % 5; };
        row.help = en_es("In a hunt, A, B, X or Y pressed while the hunter is still in a move (an attack, a roll, an item) "
                         "and ignored by the game is kept this long: when the move ends, it is pressed again, so the next "
                         "one starts at once. A press the game takes as it is (a combo) is not repeated. With the keyboard, "
                         "the mouse or a controller.",
                         "En una cacería, A, B, X o Y pulsado mientras el cazador sigue en un movimiento (un ataque, una "
                         "voltereta, un objeto) y que el juego ignora se guarda este tiempo: al terminar el movimiento se "
                         "pulsa otra vez, así el siguiente empieza enseguida. Una pulsación que el juego ya toma (un combo) "
                         "no se repite. Con el teclado, el ratón o un mando.");
        Row copy = row;
        row.menu = true;
        row.activate = [copy, names, sel]() { choices(copy, names, sel, [](int v) { s.draft.pre_input = v; }); };
        r.push_back(std::move(row));
    }
    {
        const std::vector<std::string> names = {en_es("Off", "Desactivado"), en_es("Quick (0.2 s)", "Rápido (0,2 s)"),
                                                en_es("Normal (0.3 s)", "Normal (0,3 s)"), en_es("Wide (0.45 s)", "Amplio (0,45 s)")};
        Row row;
        row.id = "pad.runuturn", row.title = en_es("Running U-turn", "Media vuelta corriendo"), row.key = "RunUTurn";
        const int sel = std::clamp(s.draft.run_uturn, 0, 3);
        row.value = names[sel];
        row.adjust = [sel](int d) { s.draft.run_uturn = (sel + d + 4) % 4; };
        row.help = en_es("In a hunt, running with the weapon sheathed, pushing the opposite direction makes the hunter "
                         "run round in a tight curve (to the left or the right) instead of stopping dead and turning. "
                         "The time is for half a turn: a shorter one turns tighter. With two opposite keys held, the "
                         "last one pressed wins.",
                         "En una cacería, corriendo con el arma enfundada, empujar en la dirección contraria hace que el "
                         "cazador gire en una curva cerrada (a la izquierda o a la derecha) en lugar de frenar en seco y "
                         "darse la vuelta. El tiempo es el de media vuelta: uno más corto gira más cerrado. Con dos "
                         "teclas opuestas pulsadas, gana la última.");
        Row copy = row;
        row.menu = true;
        row.activate = [copy, names, sel]() { choices(copy, names, sel, [](int v) { s.draft.run_uturn = v; }); };
        r.push_back(std::move(row));
    }
    {
        const std::vector<std::string> names = {en_es("Off", "Desactivado"), en_es("Do it as ZL is let go", "Al soltar ZL"),
                                                en_es("Do it as the right stick is let go", "Al soltar el stick derecho"),
                                                en_es("Do it as both are let go", "Al soltar los dos")};
        Row row;
        row.id = "pad.compass", row.title = en_es("Controller compass (ZL)", "Brújula del mando (ZL)"), row.key = "PadCompass";
        const int sel = std::clamp(s.draft.compass, 0, 3);
        row.value = names[sel];
        row.adjust = [sel](int d) { s.draft.compass = (sel + d + 4) % 4; };
        row.help = en_es("The touch screen's actions on a controller. In a hunt: R3 the target camera (the next monster), "
                         "ZR the Special Attack, ZL held opens a compass of eight: the item shortcuts 1 to 4, the "
                         "combine list, the weapon panel, the mark and the gestures, picked with the right stick. In a "
                         "town: ZR the World Map, ZL held the World Map, Hunters for Hire, Guild Cards, Friends and "
                         "Gestures. This says when the pick is done. Off: ZL, ZR and R3 as before.",
                         "Las acciones de la pantalla táctil en el mando. En una cacería: R3 la cámara de objetivo (el "
                         "siguiente monstruo), ZR el ataque especial, ZL mantenido abre una brújula de ocho: los atajos "
                         "de objetos 1 a 4, la lista de combinación, el panel del arma, la marca y los gestos, elegidos "
                         "con el stick derecho. En un pueblo: ZR el mapa del mundo, ZL mantenido el mapa del mundo, los "
                         "cazadores a sueldo, las tarjetas de gremio, los amigos y los gestos. Esto dice cuándo se hace "
                         "lo elegido. Desactivado: ZL, ZR y R3 como antes.");
        Row copy = row;
        row.menu = true;
        row.activate = [copy, names, sel]() { choices(copy, names, sel, [](int v) { s.draft.compass = v; }); };
        r.push_back(std::move(row));
    }
    action(r, "pc.controls", en_es("List of the controls", "Lista de los controles"), []() {
        close_menu(g_open);
        pc_help_show();
    });
    r.back().help = en_es("Every key, mouse button and controller button and what it does, over the game. F2 shows it too, "
                          "and F2, Esc or a click hides it.",
                          "Cada tecla, botón del ratón y botón del mando y lo que hace, sobre el juego. F2 también la muestra, "
                          "y F2, Esc o un clic la ocultan.");
    note(r, "pc.mouse.note",
         en_es("In a hunt the left click is X and the right click is A, Space is B (the roll) and Left Shift is Run: R with the weapon sheathed, Y with it out; the mouse side buttons (Mouse 4, 5) are R, for R+X and R+A. In the villages, the Gathering Hall and the game's menus the left click is A and the right click is B (a left click on the touch screen is still a tap there), Space is A (Escape stays B) and Shift is R; in menus the wheel is Left / Right in a grid and L / R in a single column (F6 changes it for a list). Each of these is a key you can change in Keyboard and mouse > Hunt keybinds and Town keybinds. Modifier keys (Ctrl, Alt) press their button when tapped alone, so Alt+Tab and Alt+Enter don't lock on.",
               "En una cacería el clic izquierdo es X y el derecho es A, Espacio es B (la voltereta) y Shift izquierdo es Correr: R con el arma enfundada, Y desenfundada; los botones laterales del ratón (Ratón 4, 5) son R, para R+X y R+A. En las aldeas, el Gremio y los menús del juego el clic izquierdo es A y el derecho es B (un clic izquierdo en la pantalla táctil sigue siendo un toque), Espacio es A (Esc sigue siendo B) y Shift es R; en los menús la rueda es Izquierda / Derecha en una cuadrícula y L / R en una sola columna (F6 la cambia para una lista). Cada uno es una tecla que puedes cambiar en Teclado y ratón > Teclas de cacería y Teclas de pueblo. Las teclas modificadoras (Ctrl, Alt) presionan su botón al tocarlas solas, así Alt+Tab y Alt+Enter no fijan el objetivo."),
         touch_look().dim);
}
void reset_pc_mouse() {
    Draft f = defaults();
    s.draft.mouse_inv_x = f.mouse_inv_x, s.draft.mouse_inv_y = f.mouse_inv_y;
    s.draft.mouse_capture = f.mouse_capture;
    s.draft.menu_mouse = f.menu_mouse;
    s.draft.fast_menu_cursor = f.fast_menu_cursor;
    s.draft.mouse_aim = f.mouse_aim;
    s.draft.pre_input = f.pre_input;
    s.draft.run_uturn = f.run_uturn;
    s.draft.compass = f.compass;
    s.draft.cursor_style = f.cursor_style;
}
[[maybe_unused]] const bool pc_menu_mouse = menu_entry("controls/keys", 20, pc_mouse_rows, reset_pc_mouse, controls_keyboard_mouse);

// ---- Controls > Controller: the controller's buttons in the menu's guides
void pc_icon_rows(std::vector<Row>& r) {
    const std::vector<std::string> names = {en_es("Auto", "Automático"), "Xbox", "PlayStation", "B A Y X",
                                            en_es("The game's letters", "Las letras del juego")};
    Row row;
    row.id = "pad.icons", row.title = en_es("Button icons", "Íconos de los botones"), row.key = "ButtonIcons";
    const int sel = std::clamp(s.draft.button_icons, 0, (int)names.size() - 1);
    row.value = names[sel];
    row.adjust = [sel, names](int d) { s.draft.button_icons = (sel + d + (int)names.size()) % (int)names.size(); };
    row.help = en_es("How the menus show your controller's buttons. Auto: as the controller in use looks (an Xbox, a "
                     "PlayStation controller, or one with B A Y X). The game's letters: its own A, B, X and Y.",
                     "Cómo muestran los menús los botones de tu mando. Automático: como se ve el mando en uso (de Xbox, de "
                     "PlayStation, o uno con B A Y X). Las letras del juego: su propia A, B, X e Y.");
    Row copy = row;
    row.menu = true;
    row.activate = [copy, names, sel]() { choices(copy, names, sel, [](int v) { s.draft.button_icons = v; }); };
    r.push_back(std::move(row));
}
void reset_pc_icons() { s.draft.button_icons = defaults().button_icons; }
[[maybe_unused]] const bool pc_menu_icons = menu_entry("controls/pad", 110, pc_icon_rows, reset_pc_icons);  // (the Controller page's PC rows, last: MHGU for PC's)

// ---- Keybinds: the PC's own rows' help
void pc_bind_help(int i, Row& row) {
    if (i == BIND_HELP)
        row.help = en_es("Shows or hides the list of the controls over the game.", "Muestra u oculta la lista de los controles sobre el juego.");
    if (i >= BIND_SCREEN_ITEM1 && i <= BIND_SCREEN_ITEM4)
        row.help = en_es("In a quest, uses that item of the item shortcuts panel on the touch screen (its first to fourth, "
                         "left to right), as a tap on it does. Only while that panel is on the touch screen.",
                         "En una misión, usa ese objeto del panel de atajos de objetos de la pantalla táctil (del primero al "
                         "cuarto, de izquierda a derecha), como un toque en él. Solo mientras ese panel está en la pantalla táctil.");
    if (i == BIND_FREE_MOUSE)
        row.help = en_es("Lets go of the captured mouse, so it can reach the touch screen and the menus, or takes it again. "
                         "Esc lets it go too.",
                         "Suelta el ratón capturado, para llegar a la pantalla táctil y a los menús, o lo captura de nuevo. "
                         "Esc también lo suelta.");
    if (i == BIND_SWAP_SCREENS)
        row.help = en_es("Swaps the top and the touch screen's places in the layout (above and below, left and right, or the "
                         "corner at the other side). Not kept for the next start.",
                         "Intercambia los lugares de la pantalla superior y la táctil en el diseño (arriba y abajo, izquierda y "
                         "derecha, o la esquina del otro lado). No se guarda para el próximo inicio.");
    if (i == BIND_WHEEL_MODE)
        row.help = en_es("In a game menu, changes what the mouse wheel does in the list under the pointer (else the last one it was on): L / R, Left / Right, or Up / Down, in turn. Kept for that list in menu_wheel.txt in the home folder (lines like 1A2B3C4D dpad_lr; lr, dpad_lr, dpad_ud). By default a grid uses Left / Right and a single column L / R.",
                         "En un menú del juego, cambia lo que hace la rueda del ratón en la lista bajo el puntero (si no, la última en que estuvo): L / R, Izquierda / Derecha, o Arriba / Abajo, por turnos. Se guarda para esa lista en menu_wheel.txt en la carpeta de inicio (líneas como 1A2B3C4D dpad_lr; lr, dpad_lr, dpad_ud). Por defecto una cuadrícula usa Izquierda / Derecha y una sola columna L / R.");
    if (i == BIND_DUMP_MENU)
        row.help = en_es("A diagnostic: while a game menu is open, writes its layouts (the panes the menu mouse reads) to "
                         "menu_dump_<n>.txt beside log.txt, to send with a report on the menu mouse.",
                         "Un diagnóstico: con un menú del juego abierto, escribe sus diseños (los paneles que lee el ratón del "
                         "menú) en menu_dump_<n>.txt junto a log.txt, para enviarlo con un informe sobre el ratón del menú.");
    if (i == BIND_WORLD_MAP)
        row.help = en_es("In a town, opens the World Map, as its button at the touch screen's bottom right does.",
                         "En un pueblo, abre el mapa del mundo, como su botón abajo a la derecha de la pantalla táctil.");
    if (i == BIND_SKIP)
        row.help = en_es("In a town, the button at the touch screen's top right: Menu while the town's map is up, and in a "
                         "scene such as the canteen's meal it skips it (START skips it too).",
                         "En un pueblo, el botón arriba a la derecha de la pantalla táctil: Menú con el mapa del pueblo, y en "
                         "una escena como la comida de la cantina la salta (START también la salta).");
    if (i == BIND_WATCH)
        row.help = en_es("A diagnostic: while on, each new screen of the game (a menu, a window, the town's touch screen, a "
                         "cutscene's buttons) is saved once as a picture and a dump of its layouts in the watch folder beside "
                         "log.txt, with an index.txt. Press it again to stop.",
                         "Un diagnóstico: activado, cada pantalla nueva del juego se guarda una vez como imagen y volcado de "
                         "sus diseños en la carpeta watch junto a log.txt, con un index.txt. Púlsalo otra vez para parar.");
    if (i == BIND_TARGET_CYCLE)
        row.help = tr("Hunt: lock onto a monster (the target camera). One large monster: locked, then off. Two: the first, the second, then off. The icons show at the top right of the screen.");
    if (i == BIND_COMBINE)
        row.help = tr("Hunt: opens the combine list, as a tap on the combine panel of the touch screen does (that panel must be in your touch panel layout).");
    if (i == BIND_WEAPON_PANEL)
        row.help = tr("Hunt: the weapon panel's up arrow (a bow's coating, a weapon's phials), as a tap on it does (that panel must be in your touch panel layout).");
    if (i == BIND_SPECIAL_ATTACK)
        row.help = tr("Hunt: the touch screen's Special Attack button (top right), shown on the screen's left while it is there.");
    if (i == BIND_MARK)
        row.help = tr("Hunt: the Mark panel's tap (that panel must be in your touch panel layout).");
    if (i == BIND_GESTURE)
        row.help = tr("Hunt: the Gestures panel's tap (that panel must be in your touch panel layout).");
    if (i == BIND_RESET_ORDER)
        row.help = tr("Combining screen: its touch button Reset order (shown at the top screen's bottom left), as a tap on it. While that button shows, these keys do only this (the game's Y keeps its other keys). A controller's R does it there too.");
    if (i >= BIND_TOWN_CARDS && i <= BIND_TOWN_HIRE)
        row.help = en_es("In a town, opens it as the town's touch screen does (also in SELECT's list of the town's actions).",
                         "En un pueblo, lo abre como la pantalla táctil del pueblo (también está en la lista de acciones del "
                         "pueblo de SELECT).");
}

// ---- the guides at the menu's foot: what each button and key does here, for the last used (a controller's buttons in
// its own look, else the keyboard's keys: pc_input.cpp draws them)
void pc_draw_guides(ImDrawList* dl, float x, float y, float right, float size) {
    const Look k = touch_look();
    ImFont* font = ImGui::GetFont();
    SettingsIcons::Ink ink;
    ink.plate = k.plate, ink.rim = k.edge, ink.rule = k.rule, ink.letter = k.ink;
    const bool pad = controls_last_device() == 2 && controls_real_pad();
    const bool keys = s.view == View::Keyboard;
    const bool remove = picker_removable();
    // (glyph: a face button 0..3, 4 L, 5 R, 6 the d-pad; key: the keyboard's)
    struct Item {
        int glyph;
        const char* key;
        const char* label;
        bool on;
    };
    const Item items[] = {
        {6, "\xE2\x86\x91\xE2\x86\x93", "Move", true},
        {0, "Enter", keys ? "Type" : "Confirm", true},
        {1, "Esc", "Back", true},
        {2, remove ? "Del" : "Ctrl+S", keys ? "Delete" : remove ? "Remove" : "Save", keys || remove || (dirty() && !confirmation())},
        {3, "H", keys ? "Space" : "Help", keys || !s.dropdown.open || !s.dropdown.help.empty()},
        {5, "Tab", keys ? "Cursor" : "Sections", s.view == View::Main || s.view == View::Page || keys},
    };
    const float text = std::floor(size * .78f), gap = size * .9f;
    auto glyph = [&](ImDrawList* d, ImVec2 p, const Item& it, const SettingsIcons::Ink& use) -> float {
        if (!pad) {
            if (keys && it.glyph == 1) return pc_key_cap(d, font, p, size, "Esc", use);
            if (keys && (it.glyph == 2 || it.glyph == 3)) return pc_key_cap(d, font, p, size, it.glyph == 2 ? "Bksp" : "Space", use);
            if (keys && it.glyph == 5) return pc_key_cap(d, font, p, size, "\xE2\x86\x90\xE2\x86\x92", use);
            return pc_key_cap(d, font, p, size, it.key, use);
        }
        if (it.glyph == 6) {
            if (d) SettingsIcons::draw(d, font, p, size, SettingsIcons::Dpad, use);
            return size;
        }
        if (it.glyph >= 4) {  // (the shoulders: L1 / R1, LB / RB, L / R)
            const int look = pc_icon_look(s.draft.button_icons);
            const char* name = look == 1 ? "LB  RB" : look == 2 ? "L1  R1" : "L  R";
            return pc_key_cap(d, font, p, size, name, use);
        }
        return d ? pc_face_glyph(d, font, p, size, it.glyph, pc_icon_look(s.draft.button_icons), use) : size;
    };
    float total = 0;
    for (const auto& it : items) total += glyph(nullptr, ImVec2(0, 0), it, ink) + size * .3f + font->CalcTextSizeA(text, FLT_MAX, 0, tr(it.label)).x + gap;
    x = std::max(x, right - total + gap);
    for (const auto& it : items) {
        SettingsIcons::Ink use = ink;
        if (!it.on) use.letter = fade(use.letter, .35f), use.rule = fade(use.rule, .35f), use.rim = fade(use.rim, .5f);
        x += glyph(dl, ImVec2(x, y), it, use) + size * .3f;
        const char* label = tr(it.label);
        ImVec2 ts = font->CalcTextSizeA(text, FLT_MAX, 0, label);
        dl->AddText(font, text, ImVec2(x, y + (size - ts.y) * .5f), it.on ? k.dim : fade(k.dim, .4f), label);
        x += ts.x + gap;
    }
}

