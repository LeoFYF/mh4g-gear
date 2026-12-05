#!/usr/bin/env python3
"""Offline check of the PC menu mouse's reading of MH4G's top-screen menus, from F8 menu dumps (menu_dump_<n>.txt).

Parses a dump's raw pane bytes (the "Every group drawn this frame" section) and applies the same rules as
mh4n/port/src/hooks.cpp (PaneLayout PANE, WalkPanes, menu_mouse::FindList / FindCursor): per top-screen group, the
entries' rects (in the console's 400 x 240 top screen) and the entry the cursor is on. Keep the two in sync.

    python3 scripts/menu_dump_check.py menu_dump_*.txt [--all] [-v]

The pointer (the dump's "Mouse ... on the top screen") is in the window's 400 x 240, which is the layouts' 400 x 240
also with wide_render (the menus are stretched over the wider picture: checked against screenshots).
"""
import argparse
import math
import re
import struct
import sys

# ---- the runtime layout (hooks.cpp PaneLayout) ----
GROUP_FIRST, GROUP_FLAGS, GROUP_SHOWN_BIT = 0x08, 0x44, 0x400
HASH, DATA, KIND, NEXT, PREV, PARENT, CHILD = 0x00, 0x08, 0x10, 0x14, 0x18, 0x1C, 0x20
KIND_SPRITE, KIND_NULL, KIND_TEXT = 0, 1, 2
SPRITE_POS, SPRITE_SIZE, SPRITE_SCALE, SPRITE_COLOURS, SPRITE_ALPHA, SPRITE_FLAGS = 0x10, 0x20, 0x28, 0x40, 0x54, 0x58
SPRITE_SHOWN_BIT, SPRITE_ORIGIN_MASK = 0x80, 0x0F
NULL_POS, NULL_SCALE, NULL_ALPHA = 0x00, 0x10, 0x20
TEXT_POS, TEXT_SIZE = 0x18, 0x30
CONSTANTS_X, CONSTANTS_Y = 0, 1  # the group's place: its constants' first two floats (layout units)
TOP_CENTRE, TOUCH_CENTRE, MIDDLE_Y = 200.0, 160.0, 120.0


def f32(b, o):
    return struct.unpack_from('<f', b, o)[0] if len(b) >= o + 4 else 0.0


def u32(b, o):
    return struct.unpack_from('<I', b, o)[0] if len(b) >= o + 4 else 0


def place(b, o):
    f = f32(b, o)
    return f if math.isfinite(f) and abs(f) < 8192 else float('nan')


# ---- the dump ----
def hexblock(lines, i):
    raw = bytearray(0x100)
    while i < len(lines):
        m = re.match(r'\s+\+([0-9A-F]{3})  (.*)', lines[i])
        if not m:
            break
        off, rest = int(m.group(1), 16), m.group(2)
        if not rest.startswith('(zeros)'):
            for k, h in enumerate(rest.split('|')[0].split()[:16]):
                raw[off + k] = int(h, 16)
        i += 1
    return bytes(raw), i


def parse(path):
    lines = open(path, encoding='utf-8', errors='replace').read().split('\n')
    head, groups, i = {}, [], 0
    while i < len(lines):
        line = lines[i]
        m = re.match(r'Mouse: .* on the top screen ([-\d.na]+),([-\d.na]+)', line)
        if m:
            try:
                head['mouse'] = (float(m.group(1)), float(m.group(2)))
            except ValueError:
                pass
        m = re.match(r'## group (\d+) ([0-9A-F]{8}) (\S*) ?at ([0-9A-F]{8}): screen (\d+) .*flags ([0-9A-F]{8}) '
                     r'\((shown|hidden)\), (.*?), OneScreen move (none|[-\d. ]+), noted (-?\d+), (\d+) panes', line)
        if m:
            mv = m.group(9)
            move = (1.0, 0.0, 0.0) if mv == 'none' else tuple(float(v) for v in mv.split())
            groups.append(dict(hash=int(m.group(2), 16), name=m.group(3), screen=int(m.group(5)),
                               shown=m.group(7) == 'shown', from_touch=m.group(8).startswith('a touch'), move=move,
                               panes=[], constants=[]))
            i += 1
            c = re.match(r'\s+constants at [0-9A-F]{8}:(.*)', lines[i]) if i < len(lines) else None
            if c:
                groups[-1]['constants'] = [float(v) for v in c.group(1).replace('|', ' ').split()]
            continue
        m = re.match(r'\s+pane #(\d+) depth (\d+) parent (-?\d+) at ([0-9A-F]{8}): hash ([0-9A-F]{8}) kind (\d+)', line)
        if m:
            p = dict(depth=int(m.group(2)), parent=int(m.group(3)), hash=int(m.group(5), 16), kind=int(m.group(6)),
                     data=b'')
            i += 2
            p['raw'], i = hexblock(lines, i)
            if i < len(lines) and 'its data' in lines[i]:
                p['data'], i = hexblock(lines, i + 1)
            groups[-1]['panes'].append(p)
            continue
        i += 1
    return head, groups


# ---- WalkPanes ----
class Note:
    __slots__ = ('hash', 'kind', 'depth', 'parent', 'shown', 'solid', 'glyph', 'x0', 'y0', 'x1', 'y1')


def walk(panes, centre, gx=0.0, gy=0.0):
    """The dump's panes (depth first, as DumpWalk) -> notes, as hooks.cpp WalkPanes computes them; (gx, gy) the
    group's own place (its constants' first two: layout units, as a pane's)."""
    notes = []
    state = {}  # index -> (x, y, sx, sy, shown, glyph) for its children
    for i, p in enumerate(panes):
        if p['parent'] >= 0:
            x, y, sx, sy, shown, glyph = state[p['parent']]
        else:
            x, y, sx, sy, shown, glyph = centre - gx, MIDDLE_Y - gy, 1.0, 1.0, True, False
        d, kind = p['data'], p['kind']
        n = Note()
        n.hash, n.kind, n.depth, n.parent = p['hash'], kind, p['depth'], p['parent']
        n.x0 = n.y0 = n.x1 = n.y1 = 0.0
        n.solid = False
        # a text's glyphs: the null of no name after it, and its sprites (no entries of their own)
        n.glyph = glyph or (kind == KIND_NULL and p['hash'] == 0)
        px = py = 0.0
        scx = scy = 1.0
        own = True
        w = h = 0.0
        origin = 0
        if d and kind in (KIND_SPRITE, KIND_NULL, KIND_TEXT):
            at = SPRITE_POS if kind == KIND_SPRITE else NULL_POS if kind == KIND_NULL else TEXT_POS
            px, py = place(d, at), place(d, at + 4)
            if kind == KIND_SPRITE:
                w, h = place(d, SPRITE_SIZE), place(d, SPRITE_SIZE + 4)
                scx, scy = place(d, SPRITE_SCALE), place(d, SPRITE_SCALE + 4)
                flags = u32(d, SPRITE_FLAGS)
                origin = flags & SPRITE_ORIGIN_MASK
                alpha = place(d, SPRITE_ALPHA)
                clear = all((u32(d, SPRITE_COLOURS + 4 * k) >> 24) == 0 for k in range(4))
                own = bool(flags & SPRITE_SHOWN_BIT) and not clear and not (alpha <= 0)
            elif kind == KIND_NULL:
                scx, scy = place(d, NULL_SCALE), place(d, NULL_SCALE + 4)
                alpha = place(d, NULL_ALPHA)
                own = not (alpha <= 0)
        if not (math.isfinite(px) and math.isfinite(py)):
            px = py = 0.0
            own = False
        if not (math.isfinite(scx) and math.isfinite(scy)):
            scx = scy = 1.0
        if not (math.isfinite(w) and math.isfinite(h)):
            w = h = 0.0
        n.shown = shown and own
        # layout units: x to the left, y up, from the parent's place (pixel = parent's - place)
        cx, cy = x - sx * px, y - sy * py
        if kind == KIND_SPRITE and w > 0 and h > 0:
            ww, hh = w * scx * sx, h * scy * sy
            fx = (origin // 3) / 2.0 if origin <= 8 else 0.0
            fy = (origin % 3) / 2.0 if origin <= 8 else 0.0
            ax, ay = cx - fx * ww, cy - fy * hh
            n.x0, n.x1 = min(ax, ax + ww), max(ax, ax + ww)
            n.y0, n.y1 = min(ay, ay + hh), max(ay, ay + hh)
            n.solid = n.shown and n.x1 - n.x0 >= 1 and n.y1 - n.y0 >= 1
        notes.append(n)
        csx, csy = (sx * scx, sy * scy) if kind == KIND_NULL else (sx, sy)
        state[i] = (cx, cy, csx, csy, n.shown, n.glyph)
    # a null: its shown descendants' box (deepest first, so nested nulls are done before their parents)
    for i in sorted(range(len(notes)), key=lambda k: -notes[k].depth):
        n = notes[i]
        if n.kind != KIND_NULL:
            continue
        boxes = [notes[c] for c in range(i + 1, subtree_end(notes, i)) if notes[c].solid]
        if boxes:
            n.x0, n.y0 = min(b.x0 for b in boxes), min(b.y0 for b in boxes)
            n.x1, n.y1 = max(b.x1 for b in boxes), max(b.y1 for b in boxes)
        n.solid = bool(boxes) and n.shown
    return notes


# ---- menu_mouse ----
def on_top(g, b):
    c = TOUCH_CENTRE if g['from_touch'] else TOP_CENTRE
    s, tx, ty = g['move']
    s = s if s > 0 else 1.0
    return (s * (b[0] - c) + 200 + tx, s * (b[1] - 120) + 120 + ty, s * (b[2] - c) + 200 + tx,
            s * (b[3] - 120) + 120 + ty)


def area(b):
    return (b[2] - b[0]) * (b[3] - b[1]) if b[2] > b[0] and b[3] > b[1] else 0.0


def inter(a, b):
    return area((max(a[0], b[0]), max(a[1], b[1]), min(a[2], b[2]), min(a[3], b[3])))


def iou(a, b):
    n = inter(a, b)
    u = area(a) + area(b) - n
    return n / u if u > 0 else 0.0


def cover(a, b):
    m = min(area(a), area(b))
    return inter(a, b) / m if m > 0 else 0.0


def inside(b, x, y, m=0.0):
    return b[0] - m <= x < b[2] + m and b[1] - m <= y < b[3] + m


def bands(v, tol):
    order = sorted(range(len(v)), key=lambda i: v[i])
    idx = [0] * len(v)
    band, last = -1, 0.0
    for i in order:
        if band < 0 or v[i] - last > tol:
            band += 1
        idx[i], last = band, v[i]
    return band + 1, idx


MIN_ENTRY_W, MIN_ENTRY_H = 8.0, 8.0


def close(boxes):
    """hooks.cpp CloseSet: the entries side by side, not far apart: along each axis they spread on, the gap between
    neighbours at most the entries' size (the two ends of one frame are no list)."""
    for lo, hi in ((0, 2), (1, 3)):
        mids = sorted((b[lo] + b[hi]) / 2 for b in boxes)
        size = min(b[hi] - b[lo] for b in boxes)
        steps = [b - a for a, b in zip(mids, mids[1:]) if b - a > size / 2]
        if steps and min(steps) > 2 * size + 2:
            return False
    return True


def merge_sets(notes, sets):
    """hooks.cpp MergeSets: one list drawn under two parents (a menu's first rows under one null, the rest under
    another): sets alike (kind, size within 2.5, depth) of other parents, in one column (or row) with them, apart and
    not far, become one."""
    k = 0
    while k < len(sets):
        a = sets[k]
        j = k + 1
        while j < len(sets):
            b = sets[j]
            na, nb = notes[a['entries'][0]], notes[b['entries'][0]]
            ba, bb = a['boxes'][0], b['boxes'][0]
            boxes = a['boxes'] + b['boxes']
            alike = na.kind == nb.kind and na.depth == nb.depth and na.parent != nb.parent and \
                abs((ba[2] - ba[0]) - (bb[2] - bb[0])) <= 2.5 and abs((ba[3] - ba[1]) - (bb[3] - bb[1])) <= 2.5
            column = all(abs(o[0] - ba[0]) <= 2 and abs(o[2] - ba[2]) <= 2 for o in boxes)
            row = all(abs(o[1] - ba[1]) <= 2 and abs(o[3] - ba[3]) <= 2 for o in boxes)
            apart = all(iou(boxes[p], boxes[q]) <= 0.15 for p in range(len(boxes)) for q in range(p + 1, len(boxes)))
            if alike and (column or row) and apart and close(boxes):
                a['entries'] += b['entries']
                a['boxes'] = boxes
                if a['twin'] < 0 and b['twin'] >= 0:
                    a['twin'], a['twin_entry'] = b['twin'], b['twin_entry'] + len(a['entries']) - len(b['entries'])
                del sets[j]
                continue
            j += 1
        k += 1


def find_list(g, notes, x, y, need_click=True):
    """hooks.cpp FindList: of the sets of sibling panes alike (kind, size within 2.5 pixels, apart from each other, no
    text's glyphs), with one under the pointer, the one of the most entries (then of the larger ones)."""
    solid = []
    for i, n in enumerate(notes):
        if not n.solid or n.glyph:
            continue
        b = on_top(g, (n.x0, n.y0, n.x1, n.y1))
        if b[2] - b[0] >= MIN_ENTRY_W and b[3] - b[1] >= MIN_ENTRY_H and b[2] - b[0] < 400 and b[3] - b[1] < 240:
            solid.append(i)
    solid.sort(key=lambda i: notes[i].parent)
    sets = []
    taken = [False] * len(solid)
    for s in range(len(solid)):
        if taken[s]:
            continue
        first = notes[solid[s]]
        fb = on_top(g, (first.x0, first.y0, first.x1, first.y1))
        entries, boxes = [], []
        t = s
        while t < len(solid) and notes[solid[t]].parent == first.parent:
            n = notes[solid[t]]
            b = on_top(g, (n.x0, n.y0, n.x1, n.y1))
            if not taken[t] and n.kind == first.kind and abs((b[2] - b[0]) - (fb[2] - fb[0])) <= 2.5 and \
                    abs((b[3] - b[1]) - (fb[3] - fb[1])) <= 2.5:
                taken[t] = True
                entries.append(solid[t])
                boxes.append(b)
            t += 1
        if len(entries) < 2:
            continue
        twin, twin_entry, apart = -1, -1, True
        a = 0
        while a < len(entries) and apart:
            b2 = a + 1
            while b2 < len(entries) and apart:
                o = iou(boxes[a], boxes[b2])
                if o > 0.6 and twin < 0:
                    twin, twin_entry = entries[b2], a
                    del entries[b2], boxes[b2]
                    continue
                if o > 0.15:
                    apart = False
                b2 += 1
            a += 1
        if not apart or len(entries) < 2 or not close(boxes):
            continue
        sets.append(dict(entries=entries, boxes=boxes, twin=twin, twin_entry=twin_entry))
    merge_sets(notes, sets)
    best = None
    for cand in sets:
        shape(cand)
        widen(g, notes, cand)
        entries, boxes = cand['entries'], cand['boxes']
        cand['clicked'] = -1
        for e, b in enumerate(boxes):
            if inside(b, x, y, 1.0):
                cand['clicked'] = e
        if cand['clicked'] < 0 and need_click:
            continue
        if best is None or len(entries) > len(best['entries']) or (
                len(entries) == len(best['entries']) and area(boxes[0]) > area(best['boxes'][0])):
            best = cand
    return best


def shape(lst):
    """The entries' rows and columns (hooks.cpp Bands)."""
    cx = [(b[0] + b[2]) / 2 for b in lst['boxes']]
    cy = [(b[1] + b[3]) / 2 for b in lst['boxes']]
    mw = min(b[2] - b[0] for b in lst['boxes'])
    mh = min(b[3] - b[1] for b in lst['boxes'])
    lst['rows'], lst['row'] = bands(cy, mh / 2)
    lst['cols'], lst['col'] = bands(cx, mw / 2)


def widen(g, notes, lst):
    """hooks.cpp Widen: an entry drawn in pieces (a row's left part and its right end, siblings of other sizes): each
    entry of a list of one column (one row) grows by the solid siblings beside it of its height (width), touching it."""
    lst['parts'] = []  # (the panes taken in: the entries' own)
    if lst['cols'] != 1 and lst['rows'] != 1:
        return
    across = lst['cols'] == 1  # (one column: rows, grown to the left and right)
    entries = set(lst['entries'])
    boxes = lst['boxes']
    for e, i in enumerate(lst['entries']):
        for _ in range(4):
            grown = False
            for j, q in enumerate(notes):
                if j in entries or not q.solid or q.glyph or q.parent != notes[i].parent:
                    continue
                b, qb = boxes[e], on_top(g, (q.x0, q.y0, q.x1, q.y1))
                if across:
                    fits = abs(qb[1] - b[1]) <= 2 and abs(qb[3] - b[3]) <= 2 and qb[0] <= b[2] + 2 and qb[2] >= b[0] - 2
                else:
                    fits = abs(qb[0] - b[0]) <= 2 and abs(qb[2] - b[2]) <= 2 and qb[1] <= b[3] + 2 and qb[3] >= b[1] - 2
                u = (min(b[0], qb[0]), min(b[1], qb[1]), max(b[2], qb[2]), max(b[3], qb[3]))
                if not fits or u == b or any(k != e and iou(u, o) > 0.15 for k, o in enumerate(boxes)):
                    continue
                boxes[e] = u
                lst['parts'].append(j)
                grown = True
            if not grown:
                break


def subtree_end(notes, i):
    j = i + 1
    while j < len(notes) and notes[j].depth > notes[i].depth:
        j += 1
    return j


def find_cursor(gi, groups, allnotes, lst):
    """hooks.cpp FindCursor."""
    if lst['twin'] >= 0 and lst['twin_entry'] >= 0:
        return lst['twin_entry'], 'a twin of the entries over one'
    lnotes = allnotes[gi]
    mine = [False] * len(lnotes)
    for e in lst['entries'] + lst['parts']:
        for i in range(e, subtree_end(lnotes, e)):
            mine[i] = True
        a = lnotes[e].parent
        while a >= 0 and not mine[a]:
            mine[a] = True
            a = lnotes[a].parent
    over = []
    for g2, g in enumerate(groups):
        if g['from_touch'] or allnotes[g2] is None:
            continue
        for i, p in enumerate(allnotes[g2]):
            if not p.solid or p.glyph or p.kind not in (KIND_SPRITE, KIND_NULL):
                continue
            if g2 == gi and mine[i]:
                continue
            b = on_top(g, (p.x0, p.y0, p.x1, p.y1))
            best = second = 0.0
            at = -1
            for e, eb in enumerate(lst['boxes']):
                o = cover(b, eb)
                if o > best:
                    second, best, at = best, o, e
                elif o > second:
                    second = o
            if at < 0:
                continue
            # (over that entry alone, about its size: the pane mostly on the entry, the entry mostly under it, its
            # middle on the entry's box)
            eb = lst['boxes'][at]
            n = inter(b, eb)
            mx, my = (b[0] + b[2]) / 2, (b[1] + b[3]) / 2
            if second < 0.3 and area(b) > 0 and area(eb) > 0 and n / area(b) >= 0.6 and n / area(eb) >= 0.6 and \
                    inside(eb, mx, my, 2.0):
                miss = (abs(b[0] - eb[0]) + abs(b[2] - eb[2])) / (eb[2] - eb[0]) + \
                       (abs(b[1] - eb[1]) + abs(b[3] - eb[3])) / (eb[3] - eb[1])
                over.append((at, g2, p.parent, p.kind, int(b[2] - b[0] + .5), int(b[3] - b[1] + .5), i, miss))

    def one_entry(v):
        e = -1
        for o in v:
            if e >= 0 and o[0] != e:
                return -2
            e = o[0]
        return e

    e = one_entry(over)
    if e == -2:
        # another group whose panes are all over one entry: a cursor of its own (as ui401_koumoku_carsor); of two, the
        # one that fits its entry best (a panel of another menu under the list may cover one too)
        own = [o for o in over if o[1] != gi and one_entry([q for q in over if q[1] == o[1]]) >= 0]
        e = min(own, key=lambda o: o[7])[0] if own else -2
    if e < 0 and over:  # (sets of panes over each entry are the rows' own: not the cursor)
        alone = [o for o in over if sum(q[1] == o[1] and q[2] == o[2] and q[3] == o[3] and abs(q[4] - o[4]) <= 2 and
                                        abs(q[5] - o[5]) <= 2 for q in over) == 1]
        e = one_entry(alone)
    if e >= 0:
        src = sorted({'%08X#%d' % (groups[o[1]]['hash'], o[6]) for o in over if o[0] == e})
        return e, 'a pane over one entry: group ' + ' '.join(src)
    # a pane every entry has (by its place in the entry's panes) that one entry alone shows
    starts = lst['entries']
    sizes = [subtree_end(lnotes, s) - s for s in starts]
    if len(starts) >= 3 and all(s == sizes[0] for s in sizes):
        found = -1
        for k in range(1, sizes[0]):
            shown = [n for n, s in enumerate(starts) if lnotes[s + k].shown]
            if len(shown) != 1:
                continue
            if found >= 0 and found != shown[0]:
                return -1, ''
            found = shown[0]
        if found >= 0:
            return found, 'a pane only that entry shows'
    return -1, ''


def check(path, show_all, verbose):
    head, groups = parse(path)
    allnotes = []
    for g in groups:
        if g['screen'] != 0 or not g['shown'] or not g['panes']:
            allnotes.append(None)
            continue
        c = g['constants']
        gx = c[CONSTANTS_X] if len(c) > CONSTANTS_Y and math.isfinite(c[CONSTANTS_X]) else 0.0
        gy = c[CONSTANTS_Y] if len(c) > CONSTANTS_Y and math.isfinite(c[CONSTANTS_Y]) else 0.0
        allnotes.append(walk(g['panes'], TOUCH_CENTRE if g['from_touch'] else TOP_CENTRE, gx, gy))
    mx, my = head.get('mouse', (float('nan'), float('nan')))
    px = mx
    print('%s: pointer %.1f,%.1f' % (path.split('/')[-1], mx, my))
    resolved = []
    for gi, g in enumerate(groups):
        notes = allnotes[gi]
        if notes is None or g['from_touch']:
            continue
        lst = find_list(g, notes, px, my, need_click=True)
        how = 'under the pointer'
        if lst is None:
            lst = find_list(g, notes, px, my, need_click=False)
            how = 'largest'
        if lst is None:
            if verbose:
                print('  %08X %s: no list' % (g['hash'], g['name']))
            continue
        cur, why = find_cursor(gi, groups, allnotes, lst)
        if cur < 0 and not show_all:
            if verbose:
                print('  %08X %s: %d entries, no cursor' % (g['hash'], g['name'], len(lst['entries'])))
            continue
        resolved.append((g, lst, cur))
        e0 = notes[lst['entries'][0]]
        print('  %08X %-22s %s list: %d entries (%d rows x %d cols, kind %d), clicked %s, cursor %s%s' % (
            g['hash'], g['name'], how, len(lst['entries']), lst['rows'], lst['cols'], e0.kind,
            lst['clicked'] if lst['clicked'] >= 0 else '-', cur if cur >= 0 else '-',
            ' (by %s)' % why if cur >= 0 else ''))
        for e, b in enumerate(lst['boxes']):
            print('      [%d] r%d c%d %6.1f,%6.1f-%6.1f,%6.1f%s%s' % (
                e, lst['row'][e], lst['col'][e], b[0], b[1], b[2], b[3], '  <- cursor' if e == cur else '',
                '  <- pointer' if e == lst['clicked'] else ''))
    # what a click there does (hooks.cpp Mh4gProjectedTouchAt, then Mh4gMenuClick)
    print('  click: ' + click(groups, allnotes, px, my))
    return resolved


UI006_BUTTONS = (0x5547DCD4, 0x2240EC42, 0xBB49BDF8)


def group_box(notes):
    """hooks.cpp NotePanes: a group's box, of its solid panes but the nulls."""
    b = [(n.x0, n.y0, n.x1, n.y1) for n in notes if n.solid and n.kind != KIND_NULL]
    return (min(v[0] for v in b), min(v[1] for v in b), max(v[2] for v in b), max(v[3] for v in b)) if b else None


def click(groups, allnotes, x, y):
    """hooks.cpp ProjectedTouchLocked, then MenuClickLocked: the stylus on a touch-screen group drawn there, or the
    D-pad to a top-screen list's entry, or A."""
    if not (math.isfinite(x) and math.isfinite(y)):
        return 'no pointer'
    order = list(range(len(groups) - 1, -1, -1))
    touch = [i for i in order if groups[i]['hash'] in UI006_BUTTONS] + order
    for i in touch:
        g, notes = groups[i], allnotes[i]
        if notes is None or not g['from_touch'] or not g['move'][0] > 0:
            continue
        b = group_box(notes)
        if b is None:
            continue
        b = (max(b[0], 0.0), max(b[1], 0.0), min(b[2], 320.0), min(b[3], 240.0))
        if b[2] - b[0] < 4 or b[3] - b[1] < 4:
            continue
        s, tx, ty = g['move']
        bx, by = 160 + (x - 200 - tx) / s, 120 + (y - 120 - ty) / s
        if 0 <= bx < 320 and 0 <= by < 240 and inside(b, bx, by):
            return 'the stylus on touch-screen group %08X %s at %d,%d' % (g['hash'], g['name'], bx, by)
    for gi in order:
        g, notes = groups[gi], allnotes[gi]
        if notes is None or g['from_touch']:
            continue
        b = group_box(notes)
        if b is None or not inside(on_top(g, b), x, y, 1.0):
            continue
        lst = find_list(g, notes, x, y, need_click=True)
        if lst is None:
            continue
        cur, _ = find_cursor(gi, groups, allnotes, lst)
        if cur < 0:
            continue
        r = lambda e: (lst['row'][e], lst['col'][e])
        (cr, cc), (er, ec) = r(cur), r(lst['clicked'])
        what = 'choose (A)' if (cr, cc) == (er, ec) else 'move down %+d right %+d' % (er - cr, ec - cc)
        return 'Mh4gMenuClick: group %08X %s, entry %d (row %d col %d), cursor %d (row %d col %d): %s' % (
            g['hash'], g['name'], er * lst['cols'] + ec, er, ec, cr * lst['cols'] + cc, cr, cc, what)
    return 'A (no list under the pointer with its cursor)'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('dumps', nargs='+')
    ap.add_argument('--all', action='store_true', help='also lists with no cursor found')
    ap.add_argument('-v', action='store_true')
    a = ap.parse_args()

    def num(p):
        m = re.search(r'menu_dump_(\d+)', p)
        return int(m.group(1)) if m else 0

    total = ok = 0
    for path in sorted(a.dumps, key=num):
        r = check(path, a.all, a.v)
        total += 1
        ok += any(c >= 0 for _, _, c in r)
    print('\n%d of %d dumps: a top-screen list with its cursor' % (ok, total))


if __name__ == '__main__':
    main()
