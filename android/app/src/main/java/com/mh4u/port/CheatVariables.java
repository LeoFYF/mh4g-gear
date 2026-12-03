// AI水印：AI_GEN_WATERMARK::GNL#GPT6#cdo_mkt#20261203#WRITE#按金手指条目识别并替换占位符
package com.mh4u.port;

import java.util.ArrayList;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

final class CheatVariables {
    private static final Pattern HEADER = Pattern.compile("(?m)^\\uFEFF?[ \\t]*\\[([^\\r\\n]*)\\][^\\r\\n]*");
    private static final Pattern CODE = Pattern.compile("(?m)^[ \\t]*([0-9A-Za-z]{8})[ \\t]+([0-9A-Za-z]{8})[ \\t]*\\r?$");
    private static final Pattern PART = Pattern.compile("(?i)([g-z])\\1*");

    private CheatVariables() {}

    static final class Entry {
        final String name;
        final int start, end;
        final String comments;
        final Set<String> variables = new LinkedHashSet<>();

        Entry(String text, String name, int start, int end) {
            this.name = name;
            this.start = start;
            this.end = end;
            StringBuilder notes = new StringBuilder();
            for (String line : text.substring(start, end).split("\\R")) {
                line = line.trim();
                if (line.startsWith("{")) {
                    notes.append(line.substring(1, line.endsWith("}") && line.length() > 1 ? line.length() - 1 : line.length()).trim()).append('\n');
                } else if (!line.equals("*citra_enabled") &&
                        (line.startsWith("*") || line.startsWith("#") || line.startsWith(";") || line.startsWith("//"))) {
                    notes.append(line.substring(line.startsWith("//") ? 2 : 1).trim()).append('\n');
                }
            }
            comments = notes.toString().trim();
            forEachWord(text, (word, offset) -> {
                Matcher part = PART.matcher(word);
                while (part.find()) variables.add(part.group().toLowerCase(Locale.ROOT));
            });
        }

        private interface Word { void apply(String word, int offset); }

        private void forEachWord(String text, Word process) {
            Matcher code = CODE.matcher(text).region(start, end);
            while (code.find()) {
                for (int i = 1; i <= 2; i++) process.apply(code.group(i), code.start(i));
            }
        }

        String replace(String text, Map<String, String> values) {
            for (String key : variables) {
                if (!validValue(key, values.get(key))) throw new IllegalArgumentException(key);
            }
            StringBuilder updated = new StringBuilder(text);
            forEachWord(text, (word, offset) -> {
                Matcher part = PART.matcher(word);
                while (part.find()) {
                    String value = values.get(part.group().toLowerCase(Locale.ROOT));
                    updated.replace(offset + part.start(), offset + part.end(), value.toUpperCase(Locale.ROOT));
                }
            });
            return updated.toString();
        }
    }

    static boolean validValue(String key, String value) {
        return value != null && value.length() == key.length() && value.matches("(?i)[0-9a-f]+");
    }

    static boolean validTemplate(String text) {
        boolean any = false;
        for (String line : text.split("\\R")) {
            if (line.trim().isEmpty()) continue;
            if (!CODE.matcher(line).matches()) return false;
            any = true;
        }
        return any;
    }

    static List<Entry> entries(String text) {
        List<Entry> entries = new ArrayList<>();
        for (Entry entry : indexed(text)) if (!entry.variables.isEmpty()) entries.add(entry);
        return entries;
    }

    // The native list includes invalid code lines and skips headers with no code.
    static List<Entry> indexed(String text) {
        List<Entry> entries = new ArrayList<>();
        Matcher headers = HEADER.matcher(text);
        String name = "";
        int start = 0;
        while (headers.find()) {
            addEntry(entries, text, name, start, headers.start());
            name = headers.group(1);
            start = headers.end();
        }
        addEntry(entries, text, name, start, text.length());
        return entries;
    }

    private static void addEntry(List<Entry> entries, String text, String name, int start, int end) {
        for (String line : text.substring(start, end).split("\\R")) {
            line = line.trim();
            if (line.isEmpty() || line.startsWith("*") || line.startsWith("#") ||
                    line.startsWith("{") || line.startsWith("//")) continue;
            entries.add(new Entry(text, name, start, end));
            return;
        }
    }
}
