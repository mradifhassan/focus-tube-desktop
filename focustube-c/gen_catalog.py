#!/usr/bin/env python3
"""
Generate focustube-c/src/catalog.c catalog data from the original JS catalog files.

Parses renderer/src/data/catalog-*.js and emits C struct initializers for:
  - subscribed channels (from channels.js)
  - built-in catalog (videos + playlists per channel)

Usage:
  python3 gen_catalog.py \
    /home/radif/Desktop/New Folder/focus-tube-desktop/renderer/src/data \
    /home/radif/Desktop/New Folder/focus-tube-desktop/focustube-c/src/catalog_data_gen.c
"""

import os
import re
import sys
import json


DATA_DIR = sys.argv[1] if len(sys.argv) > 1 else "/home/radif/Desktop/New Folder/focus-tube-desktop/renderer/src/data"
OUTPUT = sys.argv[2] if len(sys.argv) > 2 else "/home/radif/Desktop/New Folder/focus-tube-desktop/focustube-c/src/catalog_data_gen.c"


def c_str(s):
    """Escape a string for a C string literal."""
    if s is None:
        return '""'
    s = str(s)
    s = s.replace('\\', '\\\\')
    s = s.replace('"', '\\"')
    s = s.replace('\n', '\\n')
    return '"' + s + '"'


def extract_value(text, key):
    """Extract a JS object value for a key, handling nested objects/arrays."""
    # Find "key": ... and capture balanced value
    m = re.search(r'"%s"\s*:\s*' % re.escape(key), text)
    if not m:
        return None
    start = m.end()
    return parse_value(text, start)


def parse_value(text, pos):
    """Parse a JS value starting at pos. Returns (value, end_pos)."""
    # skip whitespace
    while pos < len(text) and text[pos] in ' \t\n\r':
        pos += 1
    if pos >= len(text):
        return None, pos
    c = text[pos]
    if c == '"':
        return parse_string(text, pos)
    if c == '{':
        return parse_object(text, pos)
    if c == '[':
        return parse_array(text, pos)
    if c == "'":
        return parse_string_single(text, pos)
    if c == '/' and pos + 1 < len(text) and text[pos+1] == '/':
        # line comment - skip to end of line, then continue
        end = text.find('\n', pos)
        if end == -1:
            end = len(text)
        return parse_value(text, end)
    if c == '/' and pos + 1 < len(text) and text[pos+1] == '*':
        end = text.find('*/', pos)
        if end == -1:
            return None, len(text)
        return parse_value(text, end + 2)
    # number / boolean / null / identifier
    m = re.match(r'[-+]?\d[\d\.]*|true|false|null|[A-Za-z_]\w*', text[pos:])
    if m:
        val = m.group(0)
        end = pos + m.end()
        if val == 'true':
            return True, end
        if val == 'false':
            return False, end
        if val == 'null':
            return None, end
        try:
            if '.' in val:
                return float(val), end
            return int(val), end
        except ValueError:
            return val, end
    return None, pos + 1


def parse_string(text, pos):
    """Parse a double-quoted JS string, handling escapes."""
    assert text[pos] == '"'
    pos += 1
    out = []
    while pos < len(text):
        c = text[pos]
        if c == '\\':
            pos += 1
            if pos < len(text):
                ec = text[pos]
                esc = {'n': '\n', 't': '\t', 'r': '\r', '"': '"', "'": "'", '\\': '\\', '/': '/'}.get(ec, ec)
                out.append(esc)
            pos += 1
        elif c == '"':
            pos += 1
            return ''.join(out), pos
        else:
            out.append(c)
            pos += 1
    return ''.join(out), pos


def parse_string_single(text, pos):
    assert text[pos] == "'"
    pos += 1
    out = []
    while pos < len(text):
        c = text[pos]
        if c == '\\':
            pos += 1
            if pos < len(text):
                out.append(text[pos])
            pos += 1
        elif c == "'":
            pos += 1
            return ''.join(out), pos
        else:
            out.append(c)
            pos += 1
    return ''.join(out), pos


def parse_object(text, pos):
    """Parse a JS object literal. Returns dict."""
    assert text[pos] == '{'
    pos += 1
    obj = {}
    while pos < len(text):
        # skip whitespace/comments
        while pos < len(text) and text[pos] in ' \t\n\r':
            pos += 1
        if pos >= len(text):
            break
        if text[pos] == '}':
            pos += 1
            return obj, pos
        if text[pos] == ',':
            pos += 1
            continue
        # key
        if text[pos] == '"':
            key, pos = parse_string(text, pos)
        elif text[pos] == "'":
            key, pos = parse_string_single(text, pos)
        else:
            m = re.match(r'[A-Za-z_]\w*', text[pos:])
            if m:
                key = m.group(0)
                pos += m.end()
            else:
                pos += 1
                continue
        # skip whitespace
        while pos < len(text) and text[pos] in ' \t\n\r':
            pos += 1
        if pos < len(text) and text[pos] == ':':
            pos += 1
        val, pos = parse_value(text, pos)
        obj[key] = val
    return obj, pos


def parse_array(text, pos):
    """Parse a JS array literal. Returns list."""
    assert text[pos] == '['
    pos += 1
    arr = []
    while pos < len(text):
        while pos < len(text) and text[pos] in ' \t\n\r':
            pos += 1
        if pos >= len(text):
            break
        if text[pos] == ']':
            pos += 1
            return arr, pos
        if text[pos] == ',':
            pos += 1
            continue
        val, pos = parse_value(text, pos)
        arr.append(val)
    return arr, pos


def strip_comments(text):
    """Remove line and block comments but keep string contents."""
    out = []
    i = 0
    n = len(text)
    while i < n:
        if text[i] == '"':
            # copy string
            out.append(text[i])
            i += 1
            while i < n:
                if text[i] == '\\' and i + 1 < n:
                    out.append(text[i]); out.append(text[i+1]); i += 2
                elif text[i] == '"':
                    out.append(text[i]); i += 1; break
                else:
                    out.append(text[i]); i += 1
        elif text[i] == "'":
            out.append(text[i]); i += 1
            while i < n:
                if text[i] == '\\' and i + 1 < n:
                    out.append(text[i]); out.append(text[i+1]); i += 2
                elif text[i] == "'":
                    out.append(text[i]); i += 1; break
                else:
                    out.append(text[i]); i += 1
        elif i + 1 < n and text[i] == '/' and text[i+1] == '/':
            nl = text.find('\n', i)
            if nl == -1:
                break
            i = nl + 1
        elif i + 1 < n and text[i] == '/' and text[i+1] == '*':
            end = text.find('*/', i)
            if end == -1:
                break
            i = end + 2
        else:
            out.append(text[i]); i += 1
    return ''.join(out)


def parse_file(path):
    """Parse a catalog JS file and return (channel_id, channel_name, videos, playlists)."""
    with open(path, 'r', encoding='utf-8') as f:
        raw = f.read()
    text = strip_comments(raw)

    # Find the export const XXX = { ... }
    # Locate the first top-level '{' after 'export const'
    m = re.search(r'export\s+const\s+\w+\s*=\s*\{', text)
    if not m:
        return None
    start = m.end() - 1  # position of '{'
    obj, _ = parse_object(text, start)
    return obj


def is_placeholder_id(vid):
    return vid.startswith("placeholder_")


def generate_catalog_c(data_dir):
    # Load channels
    channels = []
    ch_path = os.path.join(data_dir, 'channels.js')
    if os.path.exists(ch_path):
        with open(ch_path, 'r', encoding='utf-8') as f:
            text = strip_comments(f.read())
        m = re.search(r'export\s+const\s+CODEBASE_SUBSCRIBED_CHANNELS\s*=\s*\[', text)
        if m:
            start = m.end() - 1
            arr, _ = parse_array(text, start)
            for item in arr:
                if isinstance(item, dict):
                    channels.append(item)

    # Load per-channel catalogs
    catalogs = {}
    for fname in sorted(os.listdir(data_dir)):
        if fname.startswith('catalog-') and fname.endswith('.js'):
            obj = parse_file(os.path.join(data_dir, fname))
            if obj and isinstance(obj, dict):
                vids = obj.get('videos', [])
                pls = obj.get('playlists', [])
                # derive channel id
                cid = None
                cname = None
                if vids and isinstance(vids[0], dict):
                    cid = vids[0].get('channelId')
                    cname = vids[0].get('channelName')
                if not cid:
                    # try top-level channelId
                    cid = obj.get('channelId')
                catalogs[fname] = {
                    'channel_id': cid,
                    'channel_name': cname,
                    'videos': vids if isinstance(vids, list) else [],
                    'playlists': pls if isinstance(pls, list) else [],
                }

    lines = []
    lines.append('/**')
    lines.append(' * @file catalog_data_gen.c')
    lines.append(' * Auto-generated from renderer/src/data/catalog-*.js and channels.js')
    lines.append(' * DO NOT EDIT BY HAND — re-run gen_catalog.py to regenerate.')
    lines.append(' */')
    lines.append('#include "catalog.h"')
    lines.append('#include <string.h>')
    lines.append('')

    # ---------- subscribed channels ----------
    lines.append('/* ==================================================================== */')
    lines.append('/*  Subscribed channels (auto-generated from channels.js)             */')
    lines.append('/* ==================================================================== */')
    lines.append('GList *')
    lines.append('ft_catalog_get_subscribed_channels(void)')
    lines.append('{')
    lines.append('    GList *list = NULL;')
    for ch in channels:
        cid = ch.get('id', '')
        cname = ch.get('name', '')
        handle = ch.get('handle', '')
        acolor = ch.get('avatarColor', ch.get('avatar_color', 'bg-red-600'))
        initials = ch.get('initials', '??')
        subcount = ch.get('subscriberCount', ch.get('subscriber_count', ''))
        desc = ch.get('description', '')
        lines.append('    {')
        lines.append('        FtChannel *ch = g_new0(FtChannel, 1);')
        lines.append('        ch->id = %s;' % c_str(cid))
        lines.append('        ch->url = %s;' % c_str(ch.get('url', '')))
        lines.append('        ch->name = %s;' % c_str(cname))
        lines.append('        ch->handle = %s;' % c_str(handle))
        lines.append('        ch->avatar_color = %s;' % c_str(acolor))
        lines.append('        ch->initials = %s;' % c_str(initials))
        lines.append('        ch->subscriber_count = %s;' % c_str(subcount))
        lines.append('        ch->description = %s;' % c_str(desc))
        lines.append('        list = g_list_append(list, ch);')
        lines.append('    }')
    lines.append('    return list;')
    lines.append('}')
    lines.append('')

    # ---------- built-in catalog ----------
    lines.append('/* ==================================================================== */')
    lines.append('/*  Built-in catalog (auto-generated from catalog-*.js)               */')
    lines.append('/* ==================================================================== */')
    lines.append('GHashTable *')
    lines.append('ft_catalog_get_builtin_catalog(void)')
    lines.append('{')
    lines.append('    GHashTable *catalog = g_hash_table_new_full(g_str_hash, g_str_equal,')
    lines.append('                                                g_free, (GDestroyNotify)ft_catalog_free);')
    lines.append('')

    # Map channel id to the catalog entry we want to emit
    channel_order = [
        ('UCBA6OI6vEDK13jfoiuX694A', 'catalog-onnorokom.js'),
        ('UC8SDY8Wr6s6DIofumkZGfxg', 'catalog-alchemy.js'),
        ('logicalbeliefs1439', 'catalog-logicalbeliefs.js'),
        ('UCRmXGgiNjFfBs-t8LvF74Bw', 'catalog-onehour.js'),
    ]

    for cid, fname in channel_order:
        entry = catalogs.get(fname)
        if not entry:
            continue
        vids = entry['videos']
        pls = entry['playlists']
        lines.append('    {')
        lines.append('        FtCatalog *cat = ft_catalog_new(%s);' % c_str(cid))
        for v in vids:
            if not isinstance(v, dict):
                continue
            vid = v.get('id', '')
            if is_placeholder_id(vid):
                continue
            lines.append('        {')
            lines.append('            FtVideo *v = ft_video_new();')
            lines.append('            v->id = %s;' % c_str(v.get('id', '')))
            lines.append('            v->title = %s;' % c_str(v.get('title', '')))
            lines.append('            v->duration = %s;' % c_str(v.get('duration', '')))
            lines.append('            v->thumbnail = %s;' % c_str(v.get('thumbnail', '')))
            lines.append('            v->channel_id = %s;' % c_str(v.get('channelId', cid)))
            lines.append('            v->channel_name = %s;' % c_str(v.get('channelName', entry['channel_name'])))
            lines.append('            v->description = %s;' % c_str(v.get('description', '')))
            lines.append('            v->avatar_color = %s;' % c_str(v.get('avatarColor', 'bg-red-600')))
            lines.append('            v->initials = %s;' % c_str(v.get('initials', '??')))
            lines.append('            cat->videos = g_list_append(cat->videos, v);')
            lines.append('        }')
        for p in pls:
            if not isinstance(p, dict):
                continue
            pid = p.get('id', '')
            lines.append('        {')
            lines.append('            FtPlaylist *pl = ft_playlist_new();')
            lines.append('            pl->id = %s;' % c_str(p.get('id', '')))
            lines.append('            pl->title = %s;' % c_str(p.get('title', '')))
            lines.append('            pl->thumbnail = %s;' % c_str(p.get('thumbnail', '')))
            lines.append('            pl->channel_id = %s;' % c_str(p.get('channelId', cid)))
            lines.append('            pl->channel_name = %s;' % c_str(p.get('channelName', entry['channel_name'])))
            lines.append('            pl->video_count = %d;' % int(p.get('videoCount', 0) or 0))
            pl_vids = p.get('videos', [])
            if isinstance(pl_vids, list):
                for pvid in pl_vids:
                    lines.append('            {')
                    lines.append('                FtVideo *pv = ft_video_new();')
                    lines.append('                pv->id = %s;' % c_str(str(pvid)))
                    lines.append('                pl->videos = g_list_append(pl->videos, pv);')
                    lines.append('            }')
            lines.append('            cat->playlists = g_list_append(cat->playlists, pl);')
            lines.append('        }')
        lines.append('        g_hash_table_insert(catalog, g_strdup(cat->channel_id), cat);')
        lines.append('    }')
        lines.append('')

    lines.append('    return catalog;')
    lines.append('}')
    lines.append('')

    return '\n'.join(lines)


def main():
    c_code = generate_catalog_c(DATA_DIR)
    with open(OUTPUT, 'w', encoding='utf-8') as f:
        f.write(c_code)
    print('Wrote %s' % OUTPUT)
    # count
    n_vid = c_code.count('FtVideo *v = ft_video_new();')
    n_pl = c_code.count('FtPlaylist *pl = ft_playlist_new();')
    print('Generated videos: %d, playlists: %d' % (n_vid, n_pl))


if __name__ == '__main__':
    main()
