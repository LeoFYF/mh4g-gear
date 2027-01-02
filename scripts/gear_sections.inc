/* Menu registration adapter for the pinned 1.0.2.5 host. The host keeps ownership
 * of its menu, draft, choices, reset dialogs, touch tiles and page navigation. */
typedef void (*RowsFn)(void *);
typedef void (*ResetFn)(void);
typedef struct { void *table; RowsFn call; } PlainRows;
typedef struct { void *table; ResetFn call; } PlainReset;
extern void stock_menu_entry(const char *, int, PlainRows *, PlainReset *, void *);
extern void section_page(const char *, const char *, const char *, int, void *, void *);
extern void section_header(void *, const GearString *, const GearString *);
extern void section_set_text(GearString *, const char *);
extern void section_switch(void *,const char *,const char *,GearString *,const char *);
extern void section_pad_buttons(void *);
extern void section_deadzone(void *,const char *,const char *,int *,int,int,int,const char *,const char *);
extern void section_bow(void *);
extern void section_reset_bow_lock(void);
extern _Bool section_lock;
extern GearString section_qol[4];
extern void section_verify(void *);
extern void section_hd_reset(void);

const char gear_files_label[] = "Game files";
const char gear_files_id[] = "gameplay";
static const char textures[] = "gameplay/textures";
static const char mods[] = "mods", hunt[] = "mods/hunt", gather[] = "mods/gather";

#define PAGE(fn, id, title, parent, order) \
void fn(const char *i, const char *n, const char *p, int k, void *shown, void *link) { \
    section_page(id, title, parent, order, shown, link); \
}
PAGE(gear_hunt_page, hunt, "Hunting aids", mods, 11)
PAGE(gear_gather_page, gather, "Gathering and rewards", mods, 12)
PAGE(gear_cheat_page, i, "Manage cheats", mods, 71)
PAGE(gear_saves_page, "gameplay/saves", "Saves", gear_files_id, 10)
PAGE(gear_texture_page, textures, "Texture packs", gear_files_id, 11)

static void heading(void *r, const char *key, const char *title) {
    GearString id = small_string(key), label = {0};
    section_set_text(&label,title);
    section_header(r, &id, &label);
    if(label.small.size&1)stock_free((void*)label.large.text);
}
static void mods_first(void *r) {
    heading(r, "builtin.head", menu_label("内置功能","Built-in","Integradas"));
}
static void mods_rest(void *r) {
    heading(r, "external.head", menu_label("外部模组","External mods","Mods externos"));
}
static void cheat_heading(void *r) {
    heading(r, "cheat.head", menu_label("金手指","Cheats","Trucos"));
}
static void cheats_create(void *r) {
    append_activity(r, "page.paste", menu_label("粘贴金手指","Paste cheats","Pegar trucos"), "showCheatImport", 1, 0);
    append_activity(r, "page.new", menu_label("新建金手指","New cheat","Nuevo truco"), "showNewCheat", 1, 0);
}
static void game_file(void *r,const char *key,const char *title,const char *var,const char *method){
    const char *value=stock_getenv(var);
    if(!value||!*value){append_activity(r,key,title,method,1,0);return;}
    unsigned long a=0,b=0;
    while(title[a])a++;
    while(value[b])b++;
    char *text=stock_new(a+b+5);
    for(unsigned long i=0;i<a;i++)text[i]=title[i];
    text[a]=' ';text[a+1]=' ';text[a+2]=' ';
    for(unsigned long i=0;i<=b;i++)text[i+a+3]=value[i];
    append_activity(r,key,text,method,1,0);
    stock_free(text);
}
static void files_rest(void *r) {
    game_file(r, "files.base", menu_label("游戏本体","Base game","Juego base"), "MH4G_BASE_FILE","showBaseFile");
    game_file(r, "files.update", menu_label("补丁","Update","Actualización"), "MH4G_PATCH_FILE","showUpdateFile");
    game_file(r, "files.library", menu_label("游戏库","Game library","Biblioteca del juego"), "MH4G_LIBRARY_FILE","showGameLibrary");
    append_activity(r, "game.verify", menu_label("验证游戏文件","Verify game files","Verificar archivos"), "@verify", 1, "verify");
    append_activity(r, "files.access", menu_label("共享存储权限","Storage access","Almacenamiento"), "showStorageAccess", 1, 0);
    append_activity(r, "files.apply", menu_label("检查并应用","Check and apply","Comprobar y usar"), "showCheckFiles", 1, 0);
}
static void directory_row(void *r, const char *key, const char *name, const char *env, const char *method) {
    const char *path = stock_getenv(env);
    if (!path || *path != '/') {
        append_activity(r,key,name,method,1,0);
        return;
    }
    unsigned long a = 0, b = 0;
    while (name[a]) ++a;
    while (path[b]) ++b;
    char *label = stock_new(a+b+2);
    for (unsigned long i=0; i<a; ++i) label[i] = name[i];
    label[a] = '\n';
    for (unsigned long i=0; i<=b; ++i) label[a+1+i] = path[i];
    append_activity(r,key,label,method,1,0);
    stock_free(label);
}
static void texture_directory(void *r) {
    directory_row(r, "textures.folder", menu_label("材质目录","Texture folder","Carpeta de texturas"),
                  "MH4G_TEXTURES_DISPLAY","showTextureFolder");
}
static void save_directories(void *r) {
    directory_row(r, "save.main", menu_label("主存档","Main save","Partida principal"),
                  "MH4G_MAIN_SAVE_DISPLAY","showMainSavePath");
    directory_row(r, "save.extra", menu_label("副存档","Extra save","Datos adicionales"),
                  "MH4G_EXTRA_SAVE_DISPLAY","showExtraSavePath");
    append_activity(r, "save.export", menu_label("导出存档","Export save","Exportar partida"),"showSaveExport",1,"export");
    heading(r,"save.dlc.head",menu_label("DLC 配信","DLC","DLC"));
    append_activity(r,"save.quests",menu_label("原版配信任务","Original event quests","Misiones de evento originales"),
                    "showOriginalQuests",1,0);
}
static void reset_texture(void) {
    section_hd_reset();
    mh4g_store_textures_switch(1);
}

void gear_pad_deadzone(void *r,const char *id,const char *name,int *value,int lo,int hi,int step,
                       const char *format,const char *key) {
    section_pad_buttons(r);
    section_deadzone(r,id,name,value,lo,hi,step,format,key);
}
static void no_rows(void *r) { (void)r; }
static void controls_lock(void *r) {
    stock_add_bool(r, "lock_on", "Lock-on", &section_lock, "LockOn");
}
static void reset_lock(void) { section_lock = 1; }
static void aid_extras(void *r) {
    section_bow(r);
    section_switch(r,"qol.flex","Move to skip the flex",&section_qol[1],"qol_flex_cancel");
    section_switch(r,"qol.sharpen","B cancels sharpening",&section_qol[2],"qol_sharpen_cancel");
}
static void reset_aid_extras(void) {
    _Bool lock = section_lock;
    section_reset_bow_lock();
    section_lock = lock;
    section_set_text(&section_qol[1],"off");
    section_set_text(&section_qol[2],"off");
}
static void gather_extra(void *r) {
    section_switch(r,"qol.gather","Hold A to gather",&section_qol[0],"qol_hold_gather");
}
static void end_extra(void *r) {
    section_switch(r,"qol.rewards","No time limit on rewards",&section_qol[3],"qol_rewards_no_limit");
}
static void reset_end_extras(void) {
    section_set_text(&section_qol[0],"off");
    section_set_text(&section_qol[3],"off");
}

/* Each intercepted registration has a plain C++ function pointer target in
 * libc++ small storage. Never substitute a function pointer in a lambda.
 * Keep the original callback objects and their typed copy/destroy operators. */
#define ENTRY(fn) void fn(const char *i,int k,PlainRows *r,PlainReset *reset,void *shown)
#define ADD(page,order) stock_menu_entry(page,order,r,reset,shown)
ENTRY(gear_controls_lock) { r->call=controls_lock; reset->call=reset_lock; ADD(i,k); }
ENTRY(gear_pad_reset) { r->call=no_rows; ADD("controls/pad",81); }
/* The pinned host constructs a 0x170-byte Row. A help string is at +0x60,
 * enabled at +0x78, toggle at +0x80. Check size and ids before touching it. */
typedef struct { u8 *first, *end, *capacity; } RowList;
#ifdef GEAR_LOAD74
#include "radial92.h"
static void dial_editor(void *rows) {
    RowList *list = rows;
    const char *id = "touch.dial92";
    append_activity(rows,id,menu_label("双键罗盘（测试）","Twin dials (test)","Doble rueda (prueba)"),"toggleTouchDials",1,0);
    if (list->first && list->end-list->first >= 0x170) {
        u8 *row = list->end-0x170;
        if (same_text(row_string((GearString *)row), id)) {
            Dial92 *s=dial92();
            int on=s && READ92(s->enabled);
            section_set_text((GearString *)(row+0x30),!s ? menu_label("切换","Toggle","Cambiar") :
                    on ? menu_label("开启","On","Sí") : menu_label("关闭","Off","No"));
            section_set_text((GearString *)(row+0x60),menu_label("狩猎时滑动四向键。点道具栏，划过盘顶翻页，回中心取消。",
                "Slide from attack or R in hunts. Tap the item bar and cross the top to change pages.",
                "Desliza desde ataque o R. Cruza la parte superior para cambiar de página."));
        }
    }
    append_activity(rows,"touch.dial.keys",menu_label("罗盘改键与位置","Dial bindings and positions","Botones y posición de las ruedas"),"editTouchDials",1,0);
}
#endif
static void pad_editor(void *rows) {
    RowList *list = rows;
    const char *id = "pad.editor";
    append_activity(rows, id, menu_label("手柄映射与摇杆", "Controller mapping and sticks",
                                         "Botones y palancas del mando"), "showPadEditor", 1, 0);
    if (list->first && list->end-list->first >= 0x170) {
        u8 *row = list->end-0x170;
        if (same_text(row_string((GearString *)row), id)) {
            section_set_text((GearString *)(row+0x30), menu_label("设置", "Set up", "Configurar"));
            section_set_text((GearString *)(row+0x60),
                menu_label("调整手柄按键映射和摇杆设置。", "Configure controller buttons and sticks.",
                           "Configura los botones y las palancas del mando."));
        }
    }
    heading(rows, "touch.head", menu_label("触屏操作", "Touch controls", "Controles táctiles"));
}
// Host MENU_PAGE owns navigation, back stack, focus, and grouping. No link
// copied from the removed pages: their callbacks know the old draft layout.
#define EXT_PAGE(fn, path, title, order) \
void fn(const char *i,const char *n,const char *p,int k,void *shown,void *link){ \
    _Alignas(16) void *empty[6]={0}; \
    section_page(path,title,mods,order,shown,empty); \
}
EXT_PAGE(gear_external_page,"mods/external","Installed mods",14)
EXT_PAGE(gear_add_page,"mods/add","Add mods",15)
static void external_sources(void *r){
    heading(r,"gx.head.add",menu_label("添加模组","Add mods","Añadir mods"));
    append_activity(r,"page.gxzip",menu_label("选择 ZIP","Choose ZIP","Elegir ZIP"),"showModZip",1,0);
    append_activity(r,"page.gxfolder",menu_label("选择文件夹","Choose folder","Elegir carpeta"),"showModFolder",1,0);
}
static void external_entries(void *r){
    heading(r,"gx.head.list",menu_label("已安装模组","Installed mods","Mods instalados"));
    const char *p=stock_getenv("MH4G_GX_ROWS");
    if(!p||!*p){
        append_activity(r,"gx.empty",menu_label(!p?"正在读取模组…":"尚未添加模组","No mods","Sin mods"),"showModRefresh",0,0);
    }else if(*p=='!'){
        append_activity(r,"gx.failed",p+1,"showModRefresh",1,0);
    }else while(*p){
        unsigned long tag=0;
        char id[23]="gx.";int len=3;
        while(*p>='0'&&*p<='9'&&len<22){tag=10*tag+(*p-'0');id[len++]=*p++;}
        id[len]=0;
        if(!tag||*p++!=':'||(*p!='0'&&*p!='1'))break;
        int on=*p++=='1';
        const char *start=p;
        while(*p&&*p!='\n')p++;
        unsigned long n=p-start;
        char *name=stock_new(n+1);
        for(unsigned long i=0;i<n;i++)name[i]=start[i];
        name[n]=0;
        append_tagged(r,id,name,"toggleGearMod",1,0,tag);
        stock_free(name);
        RowList *list=r;
        if(list->end-list->first>=0x170){
            u8 *last=list->end-0x170;
            if(same_text(row_string((GearString*)last),id)){
                last[0x7e]=0;
                *(int*)(last+0x80)=on;
            }
        }
        if(*p)p++;
    }
}
static void external_actions(void *r){
    heading(r,"gx.head.rules",menu_label("普通模组可用 ZIP 或文件夹。3GX 仅支持已适配的完整原始 ZIP，仅限离线。",
            "Mod ZIP or folder. 3GX requires a supported original ZIP. Offline only.",
            "ZIP o carpeta. 3GX requiere el ZIP original compatible. Solo sin conexión."));
    append_activity(r,"page.gxconflicts",menu_label("冲突检查","Check conflicts","Ver conflictos"),"showModConflicts",1,0);
    append_activity(r,"page.gxorder",menu_label("应用建议顺序","Suggested order","Orden sugerido"),"showModOrder",1,0);
    append_activity(r,"page.gxscan",menu_label("重新扫描模组","Rescan","Volver a buscar"),"showModRefresh",1,0);
}
static void external_list(void *r){external_entries(r);external_sources(r);external_actions(r);}
static void external_add(void *r){external_sources(r);external_actions(r);external_entries(r);}
extern void section_hunting(void *);
static void hunting_rows(void *rows) {
    section_hunting(rows);
    RowList *list = rows;
    if (list->end-list->first != 7*0x170) return;
    u8 *numbers = list->first + 0x170;
    if (!same_text(row_string((GearString *)numbers), "hunt.numbers")) return;
    for (int i=1;i<=3;++i)
        numbers[i*0x170+0x78] = *(int *)(numbers+0x80)==1;
}
void gear_gather_title(void *r, const GearString *id, const GearString *title) {
    if (!menu_language) heading(r,"gather.head","采集");
    else section_header(r,id,title);
}
ENTRY(gear_hunt) { r->call=hunting_rows; ADD(hunt,10); }
ENTRY(gear_aid_extras) { r->call=aid_extras; reset->call=reset_aid_extras; ADD(hunt,20); }
ENTRY(gear_gather) { ADD(gather,k); }
ENTRY(gear_gather_extra) {
    r->call=gather_extra; reset->call=reset_end_extras; ADD(gather,55);
}
ENTRY(gear_no_reset) {
    /* Reuse an empty-reset registration for actions without a draft. */
    r->call=pad_editor; ADD(mh4g_controls_page,5);
#ifdef GEAR_LOAD74
    r->call=dial_editor; ADD(mh4g_controls_page,15);
#endif
    r->call=mods_first; ADD(mods,10);
    r->call=mods_rest; ADD(mods,13);
    r->call=external_list; ADD("mods/external",10);
    r->call=external_add; ADD("mods/add",10);
    r->call=cheat_heading; ADD(mods,70);
    r->call=cheats_create; ADD(mods,72);
    r->call=save_directories; ADD("gameplay/saves",10);
    r->call=files_rest; ADD(gear_files_id,12);
    r->call=texture_directory; ADD(textures,30);
    r->call=end_extra; ADD(gather,80);
}
ENTRY(gear_texture_toggle) { ADD(textures,10); }
ENTRY(gear_texture_size) { reset->call=reset_texture; ADD(textures,20); }

extern void section_polyline(void *, const MenuSize *, int, u32, int, float);
void gear_paint_folder(void *draw, u32 ink, float x, float y, float h, float weight) {
    MenuSize p[] = {{x-h,y-h*.7f},{x-h*.28f,y-h*.7f},{x,y-h*.38f},
                    {x+h,y-h*.38f},{x+h,y+h*.72f},{x-h,y+h*.72f}};
    section_polyline(draw,p,6,ink,0x200,weight);
    MenuSize ledge[] = {{x-h,y-h*.13f},{x+h,y-h*.13f}};
    section_polyline(draw,ledge,2,ink,0,weight*.82f);
}

typedef struct { GearString *first, *end, *capacity; } OptionText;
extern void section_add_choice(void *, const char *, const char *, int, OptionText *, void *, const char *, const GearString *);
void gear_number_options(void *r, const char *id, const char *name, int selected, OptionText *options,
                         void *setter, const char *key, const GearString *shown) {
    /* Translate just this transient vector of display labels. Stored values
       and the index passed to the host's original setter stay unchanged. */
    if (!menu_language) {
        for (GearString *p = options->first; p < options->end; p++) {
            const char *from = row_string(p), *to = mh4g_translate_label(from);
            if (to != from) section_set_text(p, to);
        }
    }
    section_add_choice(r, id, name, selected, options, setter, key, shown);
}
