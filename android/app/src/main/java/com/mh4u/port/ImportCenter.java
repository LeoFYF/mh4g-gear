// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#WRITE#增加存档材质和金手指界面
package com.mh4u.port;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.DocumentsContract;
import android.provider.Settings;
import android.text.InputType;
import android.view.Gravity;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

final class ImportCenter {
    static final int SAVES = 3, TEXTURES = 4, NEW_CHEAT = 5, CHEAT_VARIABLES = 6;
    private static final int PICK_MAIN = 51, PICK_EXTRA = 52, PICK_TEXTURE = 53, OPEN_TEXTURE = 54;
    private static final int PATH_MAIN = 55, PATH_EXTRA = 56;
    static final int STORAGE_PERMISSION = 90;
    private static final int GOOD = 0xffa2dfa2, BAD = 0xffff9680;
    private static final int MAX_CHEATS = 4 << 20;
    private static final String CHEAT_PENDING = "cheats_edit_pending.txt";
    private static final String TEXTURES_ENABLED = "enabled";
    private static final String TEXTURES_SWITCH_ENV = "MH4G_TEXTURES_ENABLED";
    private final ImportActivity activity;
    private final int mode;
    private TextView status;
    private CharSequence message = "";
    private int messageColor = Look.GOLD;
    private EditText editor;
    private Button retryCheatSave;
    private String original = "";
    private boolean busy;

    ImportCenter(ImportActivity activity, int mode, Bundle state) {
        this.activity = activity;
        this.mode = mode;
        show();
        if (editor != null && state != null && state.containsKey("cheat_draft")) {
            editor.setText(state.getString("cheat_draft"));
        }
    }

    static void open(Activity activity, int mode) {
        activity.startActivity(new Intent(activity, ImportActivity.class).putExtra(ImportActivity.KIND, mode)
                .putExtra("in_game", activity instanceof GameActivity));
    }

    static void openFromGame(int mode) {
        Activity game = org.libsdl.app.SDLActivity.getContext();
        if (game != null) game.runOnUiThread(() -> open(game, mode));
    }

    static void openCheatVariables() {
        Activity game = org.libsdl.app.SDLActivity.getContext();
        String name = android.system.Os.getenv("MH4G_CHEAT_NAME");
        String index = android.system.Os.getenv("MH4G_CHEAT_INDEX");
        int slot;
        try {
            slot = Integer.parseInt(index);
        } catch (NumberFormatException e) {
            return;
        }
        if (game != null && name != null) game.runOnUiThread(() -> game.startActivity(new Intent(game, ImportActivity.class)
                .putExtra(ImportActivity.KIND, CHEAT_VARIABLES).putExtra("cheat_name", name).putExtra("cheat_index", slot)));
    }

    static LinearLayout page(Activity a, String name) {
        LinearLayout content = new LinearLayout(a);
        content.setOrientation(LinearLayout.VERTICAL);
        int pad = Look.dp(a, 18);
        content.setPadding(pad, pad, pad, pad);
        TextView title = Look.text(a, name, 21, Look.GOLD, true);
        content.addView(title);
        ScrollView scroll = new ScrollView(a);
        scroll.setFillViewport(true);
        scroll.setBackgroundColor(Look.WINE);
        scroll.addView(content);
        scroll.setOnApplyWindowInsetsListener((view, insets) -> {
            view.setPadding(insets.getSystemWindowInsetLeft(), insets.getSystemWindowInsetTop(),
                    insets.getSystemWindowInsetRight(), insets.getSystemWindowInsetBottom());
            return insets;
        });
        a.setContentView(scroll);
        return content;
    }

    static LinearLayout row(Activity a, LinearLayout content) {
        LinearLayout row = new LinearLayout(a);
        row.setGravity(Gravity.CENTER_VERTICAL);
        content.addView(row);
        return row;
    }

    static Button button(Activity a, LinearLayout row, String label, Runnable action) {
        Button button = Look.button(a, label, true);
        button.setOnClickListener(v -> action.run());
        LinearLayout.LayoutParams layout = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, Look.dp(a, 42));
        layout.setMargins(0, Look.dp(a, 6), Look.dp(a, 8), Look.dp(a, 6));
        row.addView(button, layout);
        return button;
    }

    static void available(Button button, boolean enabled) {
        button.setEnabled(enabled);
        button.setAlpha(enabled ? 1f : 0.55f);
    }

    static boolean hasStorageAccess(Context c) {
        if (Build.VERSION.SDK_INT >= 30) return Environment.isExternalStorageManager();
        return Build.VERSION.SDK_INT < 23 || c.checkSelfPermission(android.Manifest.permission.READ_EXTERNAL_STORAGE)
                == PackageManager.PERMISSION_GRANTED;
    }

    static void storageSection(Activity a, LinearLayout content) {
        boolean granted = hasStorageAccess(a);
        Button permission = button(a, row(a, content), "共享存储权限", () -> storagePermission(a));
        available(permission, Build.VERSION.SDK_INT >= 30 || !granted);
        TextView result = Look.text(a, "", 13, Look.CREAM, false);
        feedback(result, granted, Build.VERSION.SDK_INT < 23 ? "此系统无需额外授权"
                : granted ? "已授予共享存储权限" : Build.VERSION.SDK_INT >= 30
                ? "尚未授权。请先开启「允许访问所有文件」" : "尚未授权。请先允许访问存储");
        content.addView(result);
    }

    static void feedback(TextView view, boolean ok, CharSequence text) {
        view.setTextColor(ok ? GOOD : BAD);
        view.setText(text);
    }

    private static void storagePermission(Activity a) {
        try {
            if (Build.VERSION.SDK_INT >= 30) {
                try {
                    a.startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                            Uri.parse("package:" + a.getPackageName())));
                } catch (android.content.ActivityNotFoundException | SecurityException e) {
                    a.startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
                }
            } else {
                a.requestPermissions(new String[]{android.Manifest.permission.READ_EXTERNAL_STORAGE,
                        android.Manifest.permission.WRITE_EXTERNAL_STORAGE}, STORAGE_PERMISSION);
            }
        } catch (android.content.ActivityNotFoundException | SecurityException e) {
            Toast.makeText(a, "请在系统设置中授予共享存储权限", Toast.LENGTH_LONG).show();
        }
    }

    private void show() {
        if (mode == ImportActivity.CHEATS) {
            showCheats();
        } else if (mode == NEW_CHEAT || mode == CHEAT_VARIABLES) {
            addStatus(page(activity, mode == NEW_CHEAT ? "新建金手指" : "修改变量"));
            if (mode == NEW_CHEAT) createCheat();
            else editSelectedVariables();
        } else if (mode == SAVES) showSaves();
        else showTextures();
    }

    void resume() {
        if (!busy && (mode == SAVES || mode == TEXTURES)) show();
    }

    void permissionResult(int request) {
        if (request == STORAGE_PERMISSION) resume();
    }

    void remember(Bundle state) {
        if (editor != null && editor.length() < 80_000 && !original.contentEquals(editor.getText()))
            state.putString("cheat_draft", editor.getText().toString());
    }

    boolean back() {
        if (busy) return true;
        if (editor == null) return false;
        if (original.contentEquals(editor.getText())) {
            activity.finish();
            return true;
        }
        new AlertDialog.Builder(activity).setTitle("放弃未保存的编辑？")
                .setNegativeButton("继续编辑", null)
                .setPositiveButton("放弃", (dialog, which) -> activity.finish()).show();
        return true;
    }


    private void addStatus(LinearLayout page) {
        status = Look.text(activity, "", 14, messageColor, false);
        status.setText(message);
        page.addView(status);
    }

    private void report(boolean ok, String text) {
        feedback(status, ok, text);
        message = text;
        messageColor = status.getCurrentTextColor();
    }

    private void showSaves() {
        LinearLayout page = page(activity, "存档管理");
        saveSection(page, "主存档 · title", false);
        saveSection(page, "副存档 · extitle", true);
        addStatus(page);
    }

    private void saveSection(LinearLayout page, String title, boolean extra) {
        File path = SaveParts.requested(activity, extra);
        page.addView(Look.text(activity, title, 17, Look.GOLD, true));
        page.addView(Look.text(activity, path.getAbsolutePath(), 13, Look.CREAM, false));
        if (!path.equals(SaveParts.target(activity, extra)))
            page.addView(Look.text(activity, "下次进入游戏时生效", 12, Look.GOLD, false));
        SaveParts.Detection detection = SaveParts.detect(activity, path, extra);
        TextView result = Look.text(activity, "", 13, Look.CREAM, false);
        feedback(result, detection.found, detection.message);
        page.addView(result);
        LinearLayout actions = row(activity, page);
        button(activity, actions, extra ? "导入副存档" : "导入主存档", () -> pickTree(extra ? PICK_EXTRA : PICK_MAIN, null));
        button(activity, actions, "复制路径", () -> copyPath(path));
        button(activity, actions, "更改路径", () -> chooseSavePath(extra, path));
    }

    private void chooseSavePath(boolean extra, File path) {
        if (busy) return;
        FolderBrowser.open(activity, path.isDirectory() ? path : path.getParentFile(), extra ? "选择副存档目录" : "选择主存档目录",
                File::canWrite, (dir, usable) -> usable ? "可选择已有存档目录或空目录" : "此目录不可写",
                dir -> confirmSavePath(dir, extra), () -> pickTree(extra ? PATH_EXTRA : PATH_MAIN, path), false);
    }

    private void confirmSavePath(File folder, boolean extra) {
        boolean restartGame = activity.getIntent().getBooleanExtra("in_game", false);
        new AlertDialog.Builder(activity).setTitle(extra ? "更改副存档路径" : "更改主存档路径")
                .setMessage(folder + "\n\n新目录已有存档时会读取其中的存档。空目录会复制当前存档。目录含其他文件时会使用同级存档目录，并保留原文件。"
                        + (restartGame ? "请先保存游戏进度。" : "下次进入游戏时生效。"))
                .setNegativeButton("取消", null)
                .setPositiveButton(restartGame ? "更改并重启" : "确认更改", (dialog, which) -> {
                    try {
                        SaveParts.requestPath(activity, extra, folder);
                        message = "已保存存档路径，下次启动游戏时应用";
                        messageColor = Look.GOLD;
                        showSaves();
                        if (restartGame) {
                            new AlertDialog.Builder(activity).setTitle("存档路径已保存")
                                    .setNegativeButton("稍后", null)
                                    .setPositiveButton("重启游戏", (prompt, action) -> restart()).show();
                        }
                    } catch (IOException e) {
                        report(false, e.getMessage());
                    }
                }).show();
    }

    static void configureTextures(Context c) {
        boolean enabled = texturePrefs(c).getBoolean(TEXTURES_ENABLED, true);
        syncTextureSwitch(enabled);
        try {
            android.system.Os.setenv("MH4N_HD_TEXTURES", enabled ? "1" : "0", true);
            if (enabled) android.system.Os.setenv("MH4N_TEXTURE_PACKS", textures(c).getAbsolutePath(), true);
            else android.system.Os.unsetenv("MH4N_TEXTURE_PACKS");
        } catch (android.system.ErrnoException e) {
            android.util.Log.w("MH4G", "Cannot configure custom textures", e);
        }
    }

    private static SharedPreferences texturePrefs(Context c) {
        return c.getSharedPreferences("mh4g_textures", Context.MODE_PRIVATE);
    }

    private static void syncTextureSwitch(boolean enabled) {
        try {
            android.system.Os.setenv(TEXTURES_SWITCH_ENV, enabled ? "1" : "0", true);
        } catch (android.system.ErrnoException e) {
            android.util.Log.w("MH4G", "Cannot sync custom texture setting", e);
        }
    }

    private static String saveTextureSwitch(Context c, boolean enabled) {
        texturePrefs(c).edit().putBoolean(TEXTURES_ENABLED, enabled).apply();
        syncTextureSwitch(enabled);
        return enabled ? "已启用，重启游戏后加载自定义材质" : "已停用，重启游戏后使用原版材质";
    }

    static void setTexturesFromGame(boolean enabled) {
        Activity game = org.libsdl.app.SDLActivity.getContext();
        if (game != null) game.runOnUiThread(() ->
                Toast.makeText(game, saveTextureSwitch(game, enabled), Toast.LENGTH_SHORT).show());
    }

    static File textures(Context c) {
        String chosen = AppHome.read(new File(AppHome.home(c), "textures_folder.txt"));
        if (!chosen.isEmpty()) return new File(chosen);
        String game = AppHome.read(new File(AppHome.home(c), "game_folder.txt"));
        if (!game.isEmpty()) {
            File path = new File(game, "textures");
            if (path.isDirectory() || !path.getParentFile().equals(GameImports.folder(c, null))) return path;
        }
        File publicPath = new File(Environment.getExternalStorageDirectory(), "MH4G Gear/textures");
        if (publicPath.isDirectory() && publicPath.canRead()
                || (Build.VERSION.SDK_INT >= 30 && Environment.isExternalStorageManager())) return publicPath;
        for (File media : c.getExternalMediaDirs()) {
            if (media != null) return new File(media, "textures");
        }
        return new File(AppHome.home(c), "textures");
    }

    private void showTextures() {
        LinearLayout page = page(activity, "自定义材质");
        LinearLayout mods=row(activity,page);
        button(activity,mods,"装备幻化 MOD · 设置",()->BoxUi.settings(activity));
        button(activity,mods,"3GX 管理",()->GearGX.show(activity));
        SharedPreferences prefs = texturePrefs(activity);
        Switch enabled = new Switch(activity);
        enabled.setText("启用自定义材质");
        enabled.setTextColor(Look.CREAM);
        enabled.setTextSize(15);
        enabled.setMinHeight(Look.dp(activity, 48));
        int[][] states = {{android.R.attr.state_checked}, {}};
        enabled.setThumbTintList(new ColorStateList(states, new int[]{Look.GOLD, Look.CREAM}));
        enabled.setTrackTintList(new ColorStateList(states, new int[]{Look.EDGE, Look.BRONZE}));
        enabled.setChecked(prefs.getBoolean(TEXTURES_ENABLED, true));
        enabled.setOnCheckedChangeListener((button, checked) -> report(true, saveTextureSwitch(activity, checked)));
        page.addView(enabled);
        File path = textures(activity);
        page.addView(Look.text(activity, path.getAbsolutePath(), 14, Look.CREAM, false));
        TextView result = Look.text(activity, "正在检测材质包…", 13, Look.CREAM, false);
        page.addView(result);
        LinearLayout actions = row(activity, page);
        button(activity, actions, "打开文件夹", this::openTextureFolder);
        button(activity, actions, "复制路径", () -> copyPath(path));
        button(activity, actions, "更改路径", this::chooseTextures);
        page.addView(Look.text(activity, "装备幻化（实验） · 武器限同类，同模型全局生效，重启后加载。在 MOD 管理中关闭 GearSkin 即可恢复。", 14, Look.GOLD, true));
        android.widget.Spinner part = new android.widget.Spinner(activity);
        part.setAdapter(new android.widget.ArrayAdapter<String>(activity, android.R.layout.simple_spinner_dropdown_item,
                new String[]{"男头","男胸","男腕","男腰","男腿","女头","女胸","女腕","女腰","女腿","大剑 two","太刀 swo","片手剑 one","双刀 sou","大锤 ham","狩猎笛 hue","长枪 lan","铳枪 gun","斩斧 axe","盾斧 gaxe","操虫棍 rod","弓 bow","轻弩 lbg","重弩 hbg"}));
        page.addView(part);
        EditText base = new EditText(activity), skin = new EditText(activity);
        for (EditText field : new EditText[]{base,skin}) {
            field.setHint(field==base ? "原装备模型编号（如 001）" : "外观模型编号（如 002）");
            field.setInputType(InputType.TYPE_CLASS_NUMBER);
            field.setTextColor(Look.CREAM);
            field.setHintTextColor(Look.GOLD);
            page.addView(field);
        }
        TextView info = Look.text(activity,"使用 ARC 文件名末尾三位数字，非装备道具 ID。",13,Look.CREAM,false);
        page.addView(info);
        button(activity,row(activity,page),"生成幻化 MOD",()->{
            if (busy) return;
            int pos=part.getSelectedItemPosition();
            if (pos<0) return;
            String slot=pos>=10 ? part.getSelectedItem().toString().split(" ")[1] : (pos<5?"m_":"f_")+new String[]{"helm","body","arm","wst","leg"}[pos%5];
            String from=base.getText().toString(), to=skin.getText().toString();
            busy=true;
            info.setText("正在读取装备模型…");
            new Thread(()->{
                String message;
                try {
                    File src=new File(activity.getFilesDir(),"game/source.txt");
                    if (!src.isFile()) throw new IOException("请先完成游戏导入并启动一次");
                    String line=Files.readAllLines(src.toPath()).get(0);
                    if (!line.startsWith("base=")) throw new IOException("找不到游戏本体");
                    ArmorSkin.install(AppHome.home(activity),new File(line.substring(5)),slot,from,to);
                    message="已生成 GearSkin_"+slot+from+" → "+to+"，重启后检查 MOD 开关";
                } catch (Exception e) { message="生成失败 · "+e.getMessage(); }
                String reply=message;
                activity.runOnUiThread(()->{busy=false; info.setText(reply);});
            },"armor-skin").start();
        });
        storageSection(activity, page);
        page.addView(Look.text(activity, "将解压后的材质包放在此目录，启用后重启游戏即可加载。", 13, Look.CREAM, false));
        addStatus(page);
        TextView pageStatus = status;
        new Thread(() -> {
            String problem = TexturePackCheck.problem(path);
            activity.runOnUiThread(() -> {
                if (status == pageStatus && !activity.isFinishing() && !activity.isDestroyed())
                    feedback(result, problem == null, problem == null ? "已检测到可读取的材质包" : problem);
            });
        }, "check-textures").start();
    }

    private void chooseTextures() {
        if (busy) return;
        File start = textures(activity);
        FolderBrowser.open(activity, start, "选择材质文件夹", File::canRead,
                (path, usable) -> usable ? "在这里读取材质包" : "此文件夹不可读取",
                this::saveTextureFolder, () -> pickTree(PICK_TEXTURE, start), false);
    }

    private void saveTextureFolder(File path) {
        try {
            String value = path.getCanonicalPath();
            if (value.indexOf('\n') >= 0 || value.indexOf('\r') >= 0 || !path.isDirectory() || !path.canRead())
                throw new IOException("请选择应用可以读取的本机目录");
            atomicText(new File(AppHome.home(activity), "textures_folder.txt"), value);
            message = "已保存材质路径，重启游戏后生效";
            messageColor = Look.GOLD;
            showTextures();
        } catch (IOException e) {
            report(false, e.getMessage());
        }
    }

    private void openTextureFolder() {
        File path = textures(activity);
        if (!path.isDirectory() && !path.mkdirs()) {
            report(false, "无法打开此路径。请更改路径或授予共享存储权限");
            return;
        }
        Uri folder = folderUri(path);
        if (folder != null) {
            try {
                Intent view = new Intent(Intent.ACTION_VIEW)
                        .setDataAndType(folder, DocumentsContract.Document.MIME_TYPE_DIR);
                activity.startActivity(view);
                return;
            } catch (android.content.ActivityNotFoundException | SecurityException ignored) {
            }
        }
        pickTree(OPEN_TEXTURE, path);
    }

    private void pickTree(int request, File location) {
        if (busy) return;
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        Uri folder = location != null ? folderUri(location) : null;
        if (folder != null) intent.putExtra(DocumentsContract.EXTRA_INITIAL_URI, folder);
        try {
            activity.startActivityForResult(intent, request);
        } catch (android.content.ActivityNotFoundException e) {
            report(false, "找不到系统文件管理器");
        }
    }

    private static Uri folderUri(File file) {
        String path = file.getAbsolutePath();
        String main = Environment.getExternalStorageDirectory().getAbsolutePath();
        if (path.equals(main) || path.startsWith(main + "/"))
            return DocumentsContract.buildDocumentUri("com.android.externalstorage.documents",
                    "primary:" + (path.equals(main) ? "" : path.substring(main.length() + 1)));
        if (path.startsWith("/storage/")) {
            int end = path.indexOf('/', "/storage/".length());
            if (end > 0) return DocumentsContract.buildDocumentUri("com.android.externalstorage.documents",
                    path.substring("/storage/".length(), end) + ":" + path.substring(end + 1));
        }
        return null;
    }

    private void copyPath(File path) {
        ClipboardManager clipboard = activity.getSystemService(ClipboardManager.class);
        clipboard.setPrimaryClip(ClipData.newPlainText("MH4G path", path.getAbsolutePath()));
        Toast.makeText(activity, "已复制路径", Toast.LENGTH_SHORT).show();
    }

    void result(int request, int code, Intent intent) {
        if(GearGX.result(activity,request,code,intent))return;
        if (code != Activity.RESULT_OK || intent == null || intent.getData() == null) return;
        Uri uri = intent.getData();
        if (request == PICK_TEXTURE) {
            File path = FolderBrowser.pathOf(uri);
            if (path != null) saveTextureFolder(path);
            else report(false, "无法读取所选路径。请选择本机目录");
        } else if (request == PATH_MAIN || request == PATH_EXTRA) {
            File path = FolderBrowser.pathOf(uri);
            if (path == null) report(false, "无法读写所选路径。请选择本机目录");
            else confirmSavePath(path, request == PATH_EXTRA);
        } else if (request == PICK_MAIN || request == PICK_EXTRA) {
            boolean extra = request == PICK_EXTRA;
            new AlertDialog.Builder(activity).setTitle(extra ? "导入额外存档" : "导入主存档")
                    .setMessage("检测成功后将暂存这份存档。请确认当前游戏进度已经保存。")
                    .setNegativeButton("取消", null)
                    .setPositiveButton("检测并导入", (dialog, which) -> importSave(uri, extra)).show();
        }
    }

    private void importSave(Uri uri, boolean extra) {
        busy = true;
        status.setTextColor(Look.GOLD);
        status.setText("正在读取存档…");
        new Thread(() -> {
            try {
                SaveParts.stage(activity, uri, extra);
                activity.runOnUiThread(() -> {
                    busy = false;
                    if (activity.isFinishing() || activity.isDestroyed()) return;
                    message = "";
                    messageColor = Look.GOLD;
                    showSaves();
                    if (activity.getIntent().getBooleanExtra("in_game", false)) {
                        new AlertDialog.Builder(activity).setTitle("存档检测成功")
                                .setMessage("重新启动后会备份当前存档并应用导入。")
                                .setNegativeButton("稍后", null)
                                .setPositiveButton("重启游戏", (dialog, which) -> restart()).show();
                    }
                });
            } catch (Exception e) {
                activity.runOnUiThread(() -> {
                    busy = false;
                    if (!activity.isFinishing() && !activity.isDestroyed()) report(false, "导入失败。" + e.getMessage());
                });
            }
        }, "save-import").start();
    }

    private String readCheats() throws IOException {
        File pending = new File(AppHome.home(activity), CHEAT_PENDING);
        File file = pending.isFile() ? pending : liveCheatFile();
        if (!file.isFile()) return "";
        if (file.length() > MAX_CHEATS) throw new IOException("金手指文件超过 4 MB");
        return new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8);
    }

    private String loadCheats() {
        try {
            return readCheats();
        } catch (IOException e) {
            status.setText("读取失败。 " + e.getMessage());
            return null;
        }
    }

    private void showCheats() {
        activity.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE
                | WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_HIDDEN);
        LinearLayout page = page(activity, "编辑金手指");
        page.setFocusableInTouchMode(true);
        page.requestFocus();
        LinearLayout actions = row(activity, page);
        button(activity, actions, "返回", this::back);
        Button save = button(activity, actions, "保存", this::saveCheats);
        addStatus(page);
        editor = field("粘贴 Azahar / Citra 格式的金手指", false);
        editor.setBackgroundColor(0xfffaf7ef);
        editor.setTextColor(android.graphics.Color.BLACK);
        editor.setHintTextColor(0xff56504a);
        int pad = Look.dp(activity, 10);
        editor.setPadding(pad, pad, pad, pad);
        editor.setTypeface(android.graphics.Typeface.MONOSPACE);
        editor.setMinLines(8);
        editor.setId(android.R.id.edit);
        editor.setSaveEnabled(false);
        String loaded = loadCheats();
        original = loaded == null ? "" : loaded;
        editor.setText(original);
        editor.setEnabled(loaded != null);
        save.setEnabled(loaded != null);
        page.addView(editor, new LinearLayout.LayoutParams(-1, -2));
    }

    private EditText field(String hint, boolean singleLine) {
        EditText field = new EditText(activity);
        field.setTextColor(Look.CREAM);
        field.setHintTextColor(0xffbcab97);
        field.setHint(hint);
        field.setGravity(Gravity.TOP | Gravity.START);
        field.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
                | (singleLine ? 0 : InputType.TYPE_TEXT_FLAG_MULTI_LINE));
        field.setSingleLine(singleLine);
        if (mode == NEW_CHEAT) {
            field.setTextColor(Color.BLACK);
            field.setHintTextColor(0xff56504a);
            field.setBackgroundColor(0xfffaf7ef);
            int pad = Look.dp(activity, 10);
            field.setPadding(pad, pad, pad, pad);
            LinearLayout.LayoutParams layout = new LinearLayout.LayoutParams(-1, -2);
            layout.bottomMargin = Look.dp(activity, 6);
            field.setLayoutParams(layout);
        }
        return field;
    }

    private void createCheat() {
        String text = loadCheats();
        if (text == null) return;
        LinearLayout fields = new LinearLayout(activity);
        fields.setOrientation(LinearLayout.VERTICAL);
        int pad = Look.dp(activity, 14);
        fields.setPadding(pad, 0, pad, 0);
        fields.setBackgroundColor(Look.WINE);
        EditText name = field("名称", true), comment = field("注释（可选）", false), code = field("代码", false);
        fields.addView(name);
        fields.addView(comment);
        fields.addView(code);
        ScrollView scroll = new ScrollView(activity);
        scroll.addView(fields);
        AlertDialog dialog = new AlertDialog.Builder(activity).setTitle("新建金手指").setView(scroll)
                .setNegativeButton("取消", (closed, which) -> activity.finish())
                .setOnCancelListener(closed -> activity.finish()).setPositiveButton("添加", null).create();
        dialog.show();
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            String title = name.getText().toString().trim();
            String lines = code.getText().toString().trim();
            if (title.isEmpty() || title.matches("(?s).*[\\[\\]\\r\\n].*")) {
                name.setError("请输入名称，名称不能包含方括号");
                return;
            }
            if (!CheatVariables.validTemplate(lines)) {
                code.setError("每行输入两组 8 位代码。变量可写成 xx、yy 等。");
                return;
            }
            StringBuilder entry = new StringBuilder("\n[").append(title).append("]\n");
            String notes = comment.getText().toString().trim();
            if (!notes.isEmpty()) {
                for (String line : notes.split("\\R")) entry.append("* ").append(line).append('\n');
            }
            String newText = text + entry.append(lines).append('\n');
            dialog.dismiss();
            List<CheatVariables.Entry> entries = CheatVariables.entries(newText);
            CheatVariables.Entry last = entries.isEmpty() ? null : entries.get(entries.size() - 1);
            if (last != null && last.start >= text.length()) assignVariables(newText, last, true);
            else confirmCheats(newText);
        });
    }

    private void editSelectedVariables() {
        String text = loadCheats();
        if (text == null) return;
        String name = activity.getIntent().getStringExtra("cheat_name");
        int index = activity.getIntent().getIntExtra("cheat_index", -1);
        List<CheatVariables.Entry> entries = CheatVariables.indexed(text);
        CheatVariables.Entry entry = index >= 0 && index < entries.size() ? entries.get(index) : null;
        if (entry == null || (!entry.name.equals(name) && !(entry.name.isEmpty() && "-".equals(name)))) {
            entry = null;
            for (CheatVariables.Entry candidate : entries) {
                if (!candidate.name.equals(name)) continue;
                if (entry != null) {
                    entry = null;
                    break;
                }
                entry = candidate;
            }
        }
        if (entry == null) {
            new AlertDialog.Builder(activity).setTitle("无法定位该金手指")
                    .setMessage("金手指列表与文本内容不一致。请关闭此窗口后重新选择该条目。")
                    .setPositiveButton("关闭", (dialog, which) -> activity.finish())
                    .setOnCancelListener(dialog -> activity.finish()).show();
            return;
        }
        assignVariables(text, entry, false);
    }

    private void assignVariables(String text, CheatVariables.Entry entry, boolean newCheat) {
        LinearLayout fields = new LinearLayout(activity);
        fields.setOrientation(LinearLayout.VERTICAL);
        int pad = Look.dp(activity, 14);
        fields.setPadding(pad, pad, pad, pad);
        fields.setBackgroundColor(Look.WINE);
        if (!entry.comments.isEmpty()) {
            TextView notes = Look.text(activity, entry.comments, 14, Look.CREAM, false);
            notes.setTextIsSelectable(true);
            fields.addView(notes);
        }
        if (entry.variables.isEmpty()) fields.addView(Look.text(activity, "这条金手指没有待替换的变量。", 14, Look.CREAM, false));
        Map<String, EditText> inputs = new LinkedHashMap<>();
        for (String variable : entry.variables) {
            String label = variable + "（" + variable.length() + " 位十六进制）";
            fields.addView(Look.text(activity, label, 14, Look.GOLD, true));
            EditText value = field(label, true);
            value.setFilters(new android.text.InputFilter[]{new android.text.InputFilter.LengthFilter(variable.length())});
            inputs.put(variable, value);
            fields.addView(value);
        }
        ScrollView scroll = new ScrollView(activity);
        scroll.addView(fields);
        AlertDialog.Builder builder = new AlertDialog.Builder(activity).setTitle(entry.name.isEmpty() ? "修改变量" : entry.name)
                .setView(scroll).setOnCancelListener(dialog -> activity.finish());
        if (inputs.isEmpty()) {
            builder.setPositiveButton("关闭", (dialog, which) -> activity.finish()).show();
            return;
        }
        builder.setNegativeButton("取消", (dialog, which) -> activity.finish()).setPositiveButton("应用变量", null);
        if (newCheat) builder.setNeutralButton("稍后赋值", (dialog, which) -> confirmCheats(text));
        AlertDialog dialog = builder.create();
        dialog.show();
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            Map<String, String> values = new LinkedHashMap<>();
            for (Map.Entry<String, EditText> input : inputs.entrySet()) {
                String value = input.getValue().getText().toString();
                if (!CheatVariables.validValue(input.getKey(), value)) {
                    input.getValue().setError("请输入指定位数的十六进制值（0–9、A–F）");
                    return;
                }
                values.put(input.getKey(), value);
            }
            dialog.dismiss();
            confirmCheats(entry.replace(text, values));
        });
    }

    private void saveCheats() {
        persistCheats(editor.getText().toString());
    }

    private void confirmCheats(String text) {
        new AlertDialog.Builder(activity).setTitle("保存金手指？")
                .setNegativeButton("取消", (dialog, which) -> activity.finish())
                .setPositiveButton("保存", (dialog, which) -> persistCheats(text)).show();
    }

    private void persistCheats(String text) {
        if (busy) return;
        if (text.getBytes(StandardCharsets.UTF_8).length > MAX_CHEATS) {
            status.setText("金手指文本不能超过 4 MB");
            return;
        }
        busy = true;
        new Thread(() -> {
            try {
                File file = liveCheatFile();
                saveCheatFile(file, text);
                Files.deleteIfExists(new File(AppHome.home(activity), CHEAT_PENDING).toPath());
                android.system.Os.setenv("MH4G_CHEAT_RELOAD", file.getPath(), true);
                activity.runOnUiThread(activity::finish);
            } catch (IOException | android.system.ErrnoException e) {
                activity.runOnUiThread(() -> {
                    busy = false;
                    if (activity.isFinishing() || activity.isDestroyed()) return;
                    status.setText("无法保存或刷新金手指。 " + e.getMessage());
                    if (editor == null && retryCheatSave == null) {
                        retryCheatSave = button(activity, (LinearLayout) status.getParent(), "重试保存", () -> persistCheats(text));
                    }
                });
            }
        }, "save-cheats").start();
    }

    private File liveCheatFile() {
        String path = android.system.Os.getenv("MH4G_CHEAT_FILE");
        return path == null || path.isEmpty() ? cheatFile(activity) : new File(path);
    }

    private void restart() {
        Intent intent = new Intent(activity, PhoenixActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        // Use the same extra as the launcher. The patched APK keeps the original key.
        intent.putExtra(PhoenixActivity.EXTRA_PID, android.os.Process.myPid());
        activity.startActivity(intent);
    }

    private static File cheatFile(Context c) {
        String id = ("00040000" + SaveFolder.gameTitle(c)).toUpperCase(Locale.ROOT);
        return new File(SaveFolder.local(c), "cheats/" + id + ".txt");
    }

    static void applyCheats(Context c) throws IOException {
        File pending = new File(AppHome.home(c), CHEAT_PENDING);
        if (!pending.isFile()) return;
        saveCheatFile(cheatFile(c), new String(Files.readAllBytes(pending.toPath()), StandardCharsets.UTF_8));
        if (!pending.delete()) android.util.Log.w("MH4G", "Could not clear the pending cheat edit");
    }

    private static void saveCheatFile(File file, String text) throws IOException {
        if (file.isFile()) SaveFolder.copyChecked(file, new File(file.getParentFile(), file.getName() + ".bak"));
        atomicText(file, text);
    }

    static void atomicText(File file, String text) throws IOException {
        File parent = file.getParentFile();
        if (!parent.isDirectory() && !parent.mkdirs()) throw new IOException("无法建立目录 " + parent);
        File staging = File.createTempFile("writing-", ".part", parent);
        try {
            try (java.io.FileOutputStream out = new java.io.FileOutputStream(staging)) {
                out.write(text.getBytes(StandardCharsets.UTF_8));
                out.getFD().sync();
            }
            Files.move(staging.toPath(), file.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
        } finally {
            staging.delete();
        }
    }
}
