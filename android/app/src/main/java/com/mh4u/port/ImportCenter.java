// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#WRITE#增加存档材质和金手指界面
package com.mh4u.port;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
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
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.Locale;

final class ImportCenter {
    static final int SAVES = 3, TEXTURES = 4;
    private static final int PICK_MAIN = 51, PICK_EXTRA = 52, PICK_TEXTURE = 53, OPEN_TEXTURE = 54;
    private static final int MAX_CHEATS = 4 << 20;
    private static final String CHEAT_PENDING = "cheats_edit_pending.txt";
    private final ImportActivity activity;
    private final int mode;
    private TextView status;
    private EditText editor;
    private String original = "";
    private boolean busy;

    ImportCenter(ImportActivity activity, int mode, Bundle state) {
        this.activity = activity;
        this.mode = mode;
        show();
        if (editor != null && state != null && state.containsKey("cheat_draft")) {
            editor.setText(state.getString("cheat_draft"));
        }
        if (mode == TEXTURES && state == null && activity.getIntent().getBooleanExtra("open_folder", false))
            openTextureFolder();
    }

    static void open(Activity activity, int mode) {
        activity.startActivity(new Intent(activity, ImportActivity.class)
                .putExtra(ImportActivity.KIND, mode).putExtra("open_folder", mode == TEXTURES));
    }

    static void openFromGame(int mode) {
        Activity game = org.libsdl.app.SDLActivity.getContext();
        if (game != null) game.runOnUiThread(() -> open(game, mode));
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

    static void storagePermission(Activity a) {
        try {
            if (Build.VERSION.SDK_INT >= 30) {
                a.startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + a.getPackageName())));
            } else {
                a.requestPermissions(new String[]{android.Manifest.permission.READ_EXTERNAL_STORAGE,
                        android.Manifest.permission.WRITE_EXTERNAL_STORAGE}, 90);
            }
        } catch (android.content.ActivityNotFoundException e) {
            Toast.makeText(a, "请在系统设置中授予共享存储权限", Toast.LENGTH_LONG).show();
        }
    }

    private void show() {
        if (mode == ImportActivity.CHEATS) {
            showCheats();
            return;
        }
        if (mode == SAVES) showSaves();
        else showTextures();
    }

    void resume() {
        if (!busy && mode != ImportActivity.CHEATS) show();
    }

    void remember(Bundle state) {
        if (editor != null && editor.length() < 80_000 && !original.contentEquals(editor.getText()))
            state.putString("cheat_draft", editor.getText().toString());
    }

    boolean back() {
        if (busy) return true;
        if (editor == null || original.contentEquals(editor.getText())) return false;
        new AlertDialog.Builder(activity).setTitle("放弃未保存的编辑？")
                .setNegativeButton("继续编辑", null)
                .setPositiveButton("放弃", (dialog, which) -> activity.finish()).show();
        return true;
    }

    private void addStatus(LinearLayout page) {
        status = Look.text(activity, "", 14, Look.GOLD, false);
        page.addView(status);
    }

    private void showSaves() {
        LinearLayout page = page(activity, "存档管理");
        File root = SaveFolder.active(activity);
        File sdmc = SaveFolder.sdmc(root);
        page.addView(Look.text(activity, root.getAbsolutePath(), 14, Look.CREAM, false));
        LinearLayout actions = row(activity, page);
        button(activity, actions, "复制路径", () -> copyPath(root));
        button(activity, actions, "更改路径", () -> activity.startActivity(new Intent(activity, SaveFolderActivity.class)));
        saveSection(page, "主存档 · title", new File(sdmc, "title"), PICK_MAIN);
        saveSection(page, "额外存档 · extitle", new File(sdmc, "extitle"), PICK_EXTRA);
        addStatus(page);
    }

    private void saveSection(LinearLayout page, String title, File path, int request) {
        page.addView(Look.text(activity, title, 17, Look.GOLD, true));
        page.addView(Look.text(activity, path.getAbsolutePath(), 13, Look.CREAM, false));
        LinearLayout actions = row(activity, page);
        button(activity, actions, request == PICK_MAIN ? "导入主存档" : "导入额外存档", () -> pickTree(request, null));
        button(activity, actions, "复制路径", () -> copyPath(path));
    }

    static void configureTextures(Context c) {
        try {
            android.system.Os.setenv("MH4N_TEXTURE_PACKS", textures(c).getAbsolutePath(), true);
        } catch (android.system.ErrnoException e) {
            android.util.Log.w("MH4G", "Cannot set the texture folder", e);
        }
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
        File path = textures(activity);
        page.addView(Look.text(activity, path.getAbsolutePath(), 14, Look.CREAM, false));
        LinearLayout actions = row(activity, page);
        button(activity, actions, "打开文件夹", this::openTextureFolder);
        button(activity, actions, "复制路径", () -> copyPath(path));
        button(activity, actions, "更改路径", this::chooseTextures);
        button(activity, actions, "共享存储权限", () -> storagePermission(activity));
        page.addView(Look.text(activity, "把解压后的材质包放入此处，重启游戏后加载。", 13, Look.CREAM, false));
        addStatus(page);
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
            showTextures();
            status.setText("已更改路径，重启游戏后生效");
        } catch (IOException e) {
            status.setText(e.getMessage());
        }
    }

    private void openTextureFolder() {
        File path = textures(activity);
        if (!path.isDirectory() && !path.mkdirs()) {
            status.setText("无法打开此路径。请更改路径或授予共享存储权限");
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
            status.setText("找不到系统文件管理器");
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
        if (code != Activity.RESULT_OK || intent == null || intent.getData() == null) return;
        Uri uri = intent.getData();
        if (request == PICK_TEXTURE) {
            File path = FolderBrowser.pathOf(uri);
            if (path != null) saveTextureFolder(path);
            else status.setText("请选择应用可以读取的本机目录");
        } else if (request == PICK_MAIN || request == PICK_EXTRA) {
            boolean extra = request == PICK_EXTRA;
            new AlertDialog.Builder(activity).setTitle(extra ? "导入额外存档" : "导入主存档")
                    .setMessage("会备份当前存档并重启游戏。请确认游戏进度已经保存。")
                    .setNegativeButton("取消", null)
                    .setPositiveButton("导入并重启", (dialog, which) -> importSave(uri, extra)).show();
        }
    }

    private void importSave(Uri uri, boolean extra) {
        busy = true;
        status.setText("正在读取存档…");
        new Thread(() -> {
            try {
                SaveParts.stage(activity, uri, extra);
                activity.runOnUiThread(this::restart);
            } catch (Exception e) {
                activity.runOnUiThread(() -> {
                    busy = false;
                    if (!activity.isFinishing()) status.setText("导入失败。 " + e.getMessage());
                });
            }
        }, "save-import").start();
    }

    private void showCheats() {
        activity.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE
                | WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_HIDDEN);
        LinearLayout page = page(activity, "编辑金手指");
        page.setFocusableInTouchMode(true);
        page.requestFocus();
        LinearLayout actions = row(activity, page);
        button(activity, actions, "创建金手指", this::createCheat);
        Button save = button(activity, actions, "保存并重启", this::saveCheats);
        addStatus(page);
        editor = field("粘贴 Azahar / Citra 格式的金手指", false);
        editor.setTypeface(android.graphics.Typeface.MONOSPACE);
        editor.setMinLines(8);
        editor.setId(android.R.id.edit);
        editor.setSaveEnabled(false);
        try {
            File pending = new File(AppHome.home(activity), CHEAT_PENDING);
            File file = pending.isFile() ? pending : cheatFile(activity);
            if (file.isFile()) {
                if (file.length() > MAX_CHEATS) throw new IOException("金手指文件超过 4 MB");
                original = new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8);
            }
            editor.setText(original);
        } catch (IOException e) {
            status.setText("读取失败。 " + e.getMessage());
            save.setEnabled(false);
            actions.getChildAt(0).setEnabled(false);
            editor.setEnabled(false);
        }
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
        return field;
    }

    private void createCheat() {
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
        AlertDialog dialog = new AlertDialog.Builder(activity).setTitle("创建金手指").setView(scroll)
                .setNegativeButton("取消", null).setPositiveButton("添加到文本", null).create();
        dialog.show();
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            String title = name.getText().toString().trim();
            String lines = code.getText().toString().trim();
            if (title.isEmpty() || title.matches("(?s).*[\\[\\]\\r\\n].*")) {
                name.setError("请输入名称，名称不能包含方括号");
                return;
            }
            if (!validCodes(lines)) {
                code.setError("每一行应为两组各 8 位的十六进制数字");
                return;
            }
            StringBuilder entry = new StringBuilder("\n[").append(title).append("]\n");
            String notes = comment.getText().toString().trim();
            if (!notes.isEmpty()) {
                for (String line : notes.split("\\R")) entry.append("* ").append(line).append('\n');
            }
            editor.append(entry.append(lines).append('\n'));
            dialog.dismiss();
        });
    }

    private static boolean validCodes(String text) {
        if (text.isEmpty()) return false;
        for (String line : text.split("\\R")) {
            line = line.trim();
            if (!line.isEmpty() && !line.matches("(?i)[0-9a-f]{8}\\s+[0-9a-f]{8}")) return false;
        }
        return true;
    }

    private void saveCheats() {
        String text = editor.getText().toString();
        if (text.getBytes(StandardCharsets.UTF_8).length > MAX_CHEATS) {
            status.setText("金手指文本不能超过 4 MB");
            return;
        }
        new AlertDialog.Builder(activity).setTitle("保存金手指并重启？")
                .setMessage("重启后重新加载金手指。请先保存游戏进度。")
                .setNegativeButton("取消", null)
                .setPositiveButton("保存并重启", (dialog, which) -> {
                    try {
                        atomicText(new File(AppHome.home(activity), CHEAT_PENDING), text);
                        restart();
                    } catch (IOException e) {
                        status.setText("保存失败。 " + e.getMessage());
                    }
                }).show();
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
        File file = cheatFile(c);
        if (file.isFile()) SaveFolder.copyChecked(file, new File(file.getParentFile(), file.getName() + ".bak"));
        atomicText(file, new String(Files.readAllBytes(pending.toPath()), StandardCharsets.UTF_8));
        if (!pending.delete()) android.util.Log.w("MH4G", "Could not clear the pending cheat edit");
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
