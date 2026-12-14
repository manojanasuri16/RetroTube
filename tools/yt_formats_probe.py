#!/usr/bin/env python3
"""RetroTube format probe: what each RetroYTM player client returns for videos.

Run on a PC with normal internet (stdlib only, Python 3.6+):
    python3 yt_formats_probe.py                 # default sample videos
    python3 yt_formats_probe.py VIDEOID ...     # your own videos
    python3 yt_formats_probe.py --download 18 VIDEOID   # also save itag 18 for the phone
    python3 yt_formats_probe.py --fixtures [VIDEOID]    # save full answers of the video endpoints
                                                        # (probe_out/fixtures/) for the host tests
    python3 yt_formats_probe.py --signed-in cookies.txt [VIDEOID]
        # signed-in Home, Subscriptions, history, library, Watch later, Liked
        # (probe_out/fixtures_signed_in/). The cookie file is read here only:
        # it is never printed or written, and the account bar is removed
        # from the saved answers. Keep cookies.txt to yourself.
Writes probe_out/report.md and probe_out/report.json.

Per client (the RetroYTM chain: VISIONOS, IOS_PRODUCER, ANDROID_VR) it lists
every format (itag, muxed or separate, codec, container, size, URL or cipher),
the HLS variants, the container of the first HLS segment, and a range test on
every direct H.264/AAC URL that shows whether the server stops after the start
(HTTP 403 past the first chunk, the "only the start of the song" case).
"""
import json, os, re, sys, time, urllib.request, urllib.error

SAFARI_UA = ('Mozilla/5.0 (Macintosh; Intel Mac OS X 15_7_3) AppleWebKit/605.1.15 '
             '(KHTML, like Gecko) Version/26.0 Safari/605.1.15')
CLIENTS = [  # same values as RetroYTM native-app/core/ytm.cpp DefaultClients()
    {'name': 'VISIONOS', 'id': '101', 'version': '1.02', 'make': 'Apple',
     'model': 'RealityDevice17,1', 'os': 'visionOS', 'os_version': '26.5.23O471', 'ua': SAFARI_UA},
    {'name': 'IOS_PRODUCER', 'id': '92', 'version': '0.147.945', 'make': 'Apple',
     'model': 'iPhone16,2', 'os': 'iPhone', 'os_version': '18.3.2.22D82',
     'ua': 'com.google.ios.youtubeproducer/0.147.945 (iPhone16,2; U; CPU iOS 18_3_2 like Mac OS X;)'},
    {'name': 'ANDROID_VR', 'id': '28', 'version': '1.73.21', 'make': 'Pico', 'model': 'A8110',
     'os': 'Android', 'os_version': '10', 'sdk': 29,
     'ua': 'com.google.android.apps.youtube.vr.pico/1.73.21 (Linux; U; Android 10; A8110 Build/QKQ1) gzip'},
]
DEFAULT_VIDEOS = ['aqz-KE-bpKQ',   # Big Buck Bunny (Blender, long, many qualities)
                  'jNQXAC9IVRw',   # Me at the zoo (old, low quality only)
                  'dQw4w9WgXcQ',   # a music video (music label, often stricter)
                  'M7lc1UVf-VE']   # YouTube developers sample video
_F = ('itag,url,signatureCipher,mimeType,width,height,fps,bitrate,averageBitrate,'
      'contentLength,approxDurationMs,qualityLabel,audioSampleRate,audioChannels,xtags,'
      'audioTrack(id,audioIsDefault)')
MASK = ('playabilityStatus(status,reason),videoDetails(videoId,title,lengthSeconds,isLive),'
        'streamingData(expiresInSeconds,hlsManifestUrl,serverAbrStreamingUrl,'
        'formats(%s),adaptiveFormats(%s))' % (_F, _F))
WEB_UA = 'Mozilla/5.0 (X11; Linux x86_64; rv:128.0) Gecko/20100101 Firefox/128.0'
CHUNK = 262144


def http(url, headers=None, body=None, timeout=30):
    """-> (status, headers dict, bytes); never raises on HTTP errors."""
    req = urllib.request.Request(url, data=body, headers=headers or {})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, dict(r.headers), r.read()
    except urllib.error.HTTPError as e:
        return e.code, dict(e.headers or {}), e.read() if e.fp else b''
    except Exception as e:  # network error
        return 0, {}, str(e).encode()


def visitor_data():
    st, _, html = http('https://www.youtube.com/', {'Cookie': 'SOCS=CAI', 'User-Agent': SAFARI_UA})
    m = re.search(rb'"VISITOR_DATA":"([^"]+)"', html)
    return m.group(1).decode().replace('%3D', '=') if m else ''


def player(c, vid, visitor):
    ctx = {'clientName': c['name'], 'clientVersion': c['version'], 'userAgent': c['ua'],
           'hl': 'en', 'gl': 'US', 'deviceMake': c['make'], 'deviceModel': c['model'],
           'osName': c['os'], 'osVersion': c['os_version']}
    if visitor:
        ctx['visitorData'] = visitor
    if c.get('sdk'):
        ctx['androidSdkVersion'] = c['sdk']
    body = json.dumps({'context': {'client': ctx}, 'videoId': vid,
                       'contentCheckOk': True, 'racyCheckOk': True}).encode()
    h = {'Content-Type': 'application/json', 'User-Agent': c['ua'],
         'X-YouTube-Client-Name': c['id'], 'X-YouTube-Client-Version': c['version'],
         'Origin': 'https://www.youtube.com', 'X-Goog-FieldMask': MASK}
    if visitor:
        h['X-Goog-Visitor-Id'] = visitor
    st, _, data = http('https://www.youtube.com/youtubei/v1/player?prettyPrint=false', h, body)
    try:
        return st, json.loads(data.decode('utf-8'))
    except Exception:
        return st, {'_raw': data[:300].decode('latin-1')}


def classify(f):
    """-> dict with kind (muxed/video/audio), codec, container, playable_808 guess."""
    mime = f.get('mimeType', '')
    m = re.match(r'(\w+)/([\w-]+);\s*codecs="([^"]*)"', mime)
    major, cont, codecs = (m.group(1), m.group(2), m.group(3)) if m else ('?', '?', '')
    cl = [x.strip() for x in codecs.split(',') if x.strip()]
    has_v = any(x.split('.')[0] in ('avc1', 'vp9', 'vp09', 'av01', 'mp4v', 'hev1', 'hvc1') for x in cl)
    has_a = any(x.split('.')[0] in ('mp4a', 'opus', 'vorbis', 'ac-3', 'ec-3') for x in cl)
    kind = 'muxed' if (has_v and has_a) else ('video' if has_v else 'audio')
    v_ok = all(x.startswith('avc1') or x.startswith('mp4v') for x in cl if not x.startswith('mp4a'))
    a_ok = all(x.startswith('mp4a') for x in cl if x.split('.')[0] in ('mp4a', 'opus', 'vorbis', 'ac-3', 'ec-3'))
    return {'kind': kind, 'codecs': codecs, 'container': cont,
            'h264_aac': bool(v_ok and a_ok and cont in ('mp4', '3gpp'))}


def avc_profile(codecs):
    """'avc1.42001E' -> 'Baseline 3.0' (from the RFC 6381 profile_idc and level)."""
    m = re.search(r'avc1\.([0-9A-Fa-f]{2})[0-9A-Fa-f]{2}([0-9A-Fa-f]{2})', codecs)
    if not m:
        return ''
    p = {0x42: 'Baseline', 0x4D: 'Main', 0x58: 'Extended', 0x64: 'High'}.get(int(m.group(1), 16), 'p%s' % m.group(1))
    lv = int(m.group(2), 16)
    return '%s %d.%d' % (p, lv // 10, lv % 10)


def parse_master(text):
    """HLS master -> (variants, audio media); variants: dicts of the STREAM-INF attributes + uri."""
    def attrs(s):
        return dict((k, v.strip('"')) for k, v in re.findall(r'([A-Z0-9-]+)=("[^"]*"|[^,]*)', s))
    lines = text.splitlines()
    var, aud = [], []
    for i, l in enumerate(lines):
        if l.startswith('#EXT-X-STREAM-INF:'):
            a = attrs(l[18:])
            j = i + 1
            while j < len(lines) and (not lines[j] or lines[j].startswith('#')):
                j += 1
            a['uri'] = lines[j] if j < len(lines) else ''
            var.append(a)
        elif l.startswith('#EXT-X-MEDIA:') and 'TYPE=AUDIO' in l:
            aud.append(attrs(l[13:]))
    return var, aud


def first_segment_url(media_text, base):
    for l in media_text.splitlines():
        if l.startswith('#EXT-X-MAP:'):
            m = re.search(r'URI="([^"]+)"', l)
            if m:
                return urljoin(base, m.group(1)), 'init'
        if l and not l.startswith('#'):
            return urljoin(base, l), 'segment'
    return '', ''


def urljoin(base, u):
    from urllib.parse import urljoin as j
    return j(base, u)


def sniff(b):
    if b[:1] == b'\x47' and len(b) > 188 and b[188:189] == b'\x47':
        return 'MPEG-TS'
    if b[4:8] in (b'ftyp', b'styp', b'moof', b'sidx'):
        return 'MP4 (%s first)' % b[4:8].decode()
    if b[:3] == b'ID3':
        return 'packed audio (ID3 + ADTS)'
    if b[:2] in (b'\xff\xf1', b'\xff\xf9'):
        return 'ADTS'
    return 'unknown %r' % b[:8]


def range_test(url, ua, length):
    """GET 256 KB at several offsets; 403 after offset 0 = server serves only the start."""
    offs = [0, 1 << 20, 5 << 20]
    if length:
        offs += [length // 2, max(0, length - CHUNK)]
    res = []
    for o in sorted(set(x for x in offs if not length or x < length)):
        t = time.time()
        st, h, b = http(url, {'User-Agent': ua, 'Range': 'bytes=%d-%d' % (o, o + CHUNK - 1)})
        dt = time.time() - t
        res.append({'offset': o, 'status': st, 'bytes': len(b),
                    'kB_s': round(len(b) / 1024.0 / dt, 1) if dt > 0 else 0})
    # one bigger range: is a long ranged read slowed down?
    if length and length > (8 << 20):
        t = time.time()
        st, h, b = http(url, {'User-Agent': ua, 'Range': 'bytes=%d-%d' % (2 << 20, (6 << 20) - 1)}, timeout=120)
        dt = time.time() - t
        res.append({'offset': 2 << 20, 'size': '4 MB', 'status': st, 'bytes': len(b),
                    'kB_s': round(len(b) / 1024.0 / dt, 1) if dt > 0 else 0})
    return res


def download(url, ua, length, path):
    with open(path, 'wb') as out:
        pos, step = 0, 2 << 20
        while not length or pos < length:
            end = pos + step - 1
            if length:
                end = min(end, length - 1)
            st, h, b = http(url, {'User-Agent': ua, 'Range': 'bytes=%d-%d' % (pos, end)}, timeout=120)
            if st not in (200, 206) or not b:
                return 'stopped at %d with HTTP %s' % (pos, st)
            out.write(b)
            pos += len(b)
            if not length and len(b) < step:
                break
    return 'ok %d bytes' % pos


def probe(vid, visitor, want_dl, outdir):
    out = {'video': vid, 'clients': []}
    for c in CLIENTS:
        st, j = player(c, vid, visitor)
        ps = j.get('playabilityStatus', {})
        sd = j.get('streamingData', {})
        cr = {'client': c['name'], 'http': st, 'status': ps.get('status'), 'reason': ps.get('reason'),
              'expires_s': sd.get('expiresInSeconds'), 'hls': bool(sd.get('hlsManifestUrl')),
              'sabr_only': bool(sd.get('serverAbrStreamingUrl')) and not sd.get('formats') and not sd.get('adaptiveFormats'),
              'formats': [], 'hls_variants': [], 'hls_audio': [], 'hls_segment': ''}
        for src, lst in (('formats', sd.get('formats') or []), ('adaptive', sd.get('adaptiveFormats') or [])):
            for f in lst:
                k = classify(f)
                size = int(f.get('contentLength') or 0)
                row = {'list': src, 'itag': f.get('itag'), 'kind': k['kind'], 'codecs': k['codecs'],
                       'profile': avc_profile(k['codecs']), 'container': k['container'],
                       'res': '%sx%s' % (f.get('width'), f.get('height')) if f.get('width') else '',
                       'fps': f.get('fps'), 'kbps': int(f.get('averageBitrate') or f.get('bitrate') or 0) // 1000,
                       'size_mb': round(size / 1048576.0, 1), 'url': 'url' if f.get('url') else (
                           'cipher' if (f.get('signatureCipher') or f.get('cipher')) else 'none'),
                       'h264_aac': k['h264_aac'], 'xtags': f.get('xtags', '')}
                if row['url'] == 'url' and row['h264_aac'] and row['kind'] in ('muxed', 'video', 'audio') \
                        and (row['kind'] != 'video' or (f.get('height') or 0) <= 720):
                    row['range'] = range_test(f['url'], c['ua'], size)
                    if want_dl and str(f.get('itag')) in want_dl:
                        p = os.path.join(outdir, '%s_%s_itag%s.%s' % (vid, c['name'], f.get('itag'), k['container']))
                        row['download'] = download(f['url'], c['ua'], size, p) + ' -> ' + p
                cr['formats'].append(row)
        if sd.get('hlsManifestUrl'):
            mst, _, m = http(sd['hlsManifestUrl'], {'User-Agent': c['ua']})
            var, aud = parse_master(m.decode('utf-8', 'replace'))
            cr['hls_master_http'] = mst
            for v in var:
                cr['hls_variants'].append({k: v.get(k, '') for k in ('RESOLUTION', 'CODECS', 'BANDWIDTH',
                                                                       'FRAME-RATE', 'AUDIO', 'uri')})
            for a in aud:
                cr['hls_audio'].append({k: a.get(k, '') for k in ('GROUP-ID', 'NAME', 'DEFAULT', 'URI')})
            # first segment of the smallest H.264 variant at 360p or more
            cand = [v for v in var if 'avc1' in v.get('CODECS', '')]
            cand.sort(key=lambda v: int(v.get('BANDWIDTH', '0') or 0))
            pick = next((v for v in cand if 'x' in v.get('RESOLUTION', '') and
                         int(v['RESOLUTION'].split('x')[1]) >= 360), cand[0] if cand else None)
            if pick:
                _, _, mt = http(urljoin(sd['hlsManifestUrl'], pick['uri']), {'User-Agent': c['ua']})
                su, what = first_segment_url(mt.decode('utf-8', 'replace'), urljoin(sd['hlsManifestUrl'], pick['uri']))
                if su:
                    sst, _, sb = http(su, {'User-Agent': c['ua'], 'Range': 'bytes=0-4095'})
                    cr['hls_segment'] = '%s %s: HTTP %s, %s' % (pick.get('RESOLUTION'), what, sst, sniff(sb))
        for k in ('hls_variants', 'hls_audio'):
            for v in cr[k]:
                v.pop('uri', None); v.pop('URI', None)   # long signed URLs: keep out of the report
        out['clients'].append(cr)
    return out


# ---- sample answers for the host tests (--fixtures): the full JSON of each video endpoint
WEB_CLIENT = {'clientName': 'WEB', 'clientVersion': '2.20251201.01.00', 'hl': 'en', 'gl': 'US'}


def web_session():
    """-> (visitor, clientVersion) from the www.youtube.com page."""
    st, _, html = http('https://www.youtube.com/', {'Cookie': 'SOCS=CAI', 'User-Agent': WEB_UA})
    v = re.search(rb'"VISITOR_DATA":"([^"]+)"', html)
    c = re.search(rb'"INNERTUBE_CLIENT_VERSION":"([^"]+)"', html)
    return (v.group(1).decode().replace('%3D', '=') if v else '',
            c.group(1).decode() if c else WEB_CLIENT['clientVersion'])


def web_call(endpoint, body, visitor, version, cookie=''):
    client = dict(WEB_CLIENT, clientVersion=version)
    if visitor:
        client['visitorData'] = visitor
    b = dict(body, context={'client': client})
    h = {'Content-Type': 'application/json', 'User-Agent': WEB_UA, 'Origin': 'https://www.youtube.com',
         'X-YouTube-Client-Name': '1', 'X-YouTube-Client-Version': version}
    if visitor:
        h['X-Goog-Visitor-Id'] = visitor
    h.update(auth_headers(cookie))
    st, _, data = http('https://www.youtube.com/youtubei/v1/%s?prettyPrint=false' % endpoint, h,
                       json.dumps(b).encode())
    return st, data


# ---- signed-in calls (--signed-in): same cookie.txt and SAPISIDHASH as RetroYTM's auth.py
WWW = 'https://www.youtube.com'


def parse_cookie(text):
    """cookies.txt (Netscape export) or a copied Cookie header -> 'a=b; c=d' for youtube.com."""
    pairs, seen = [], set()
    for line in text.replace('\r', '\n').split('\n'):
        s = line.strip()
        if s.startswith('#HttpOnly_'):
            s = s[len('#HttpOnly_'):]
        elif not s or s.startswith('#'):
            continue
        parts = s.split('\t')
        if len(parts) >= 7:
            dom = parts[0].lstrip('.').lower()
            if (dom == 'youtube.com' or dom.endswith('.youtube.com')) and parts[5] not in seen:
                seen.add(parts[5]); pairs.append((parts[5].strip(), parts[6].strip()))
            continue
        if s.lower().startswith('cookie:'):
            s = s[7:]
        for p in s.split(';'):
            if '=' in p:
                k, v = p.split('=', 1)
                if k.strip() and k.strip() not in seen:
                    seen.add(k.strip()); pairs.append((k.strip(), v.strip()))
    return '; '.join('%s=%s' % kv for kv in pairs)


def sapisid(cookie):
    d = dict(p.strip().split('=', 1) for p in cookie.split(';') if '=' in p)
    return d.get('__Secure-3PAPISID') or d.get('SAPISID') or ''


def auth_headers(cookie, now=None):
    import hashlib
    sid = cookie and sapisid(cookie)
    if not sid:
        return {}
    ts = int(now or time.time())
    sig = hashlib.sha1(('%d %s %s' % (ts, sid, WWW)).encode()).hexdigest()
    return {'Cookie': cookie + '; SOCS=CAI', 'Authorization': 'SAPISIDHASH %d_%s' % (ts, sig),
            'X-Goog-AuthUser': '0', 'X-Origin': WWW, 'Referer': WWW + '/'}


def strip_private(o):
    """Drop the account bar and tracking context before a signed-in answer is saved."""
    if isinstance(o, dict):
        return {k: strip_private(v) for k, v in o.items()
                if k not in ('topbar', 'responseContext', 'trackingParams', 'loggingContext')}
    if isinstance(o, list):
        return [strip_private(x) for x in o]
    return o


def signed_in(cookie_path, vid, outdir):
    d = os.path.join(outdir, 'fixtures_signed_in')
    os.makedirs(d, exist_ok=True)
    with open(cookie_path, 'r', encoding='latin-1') as f:
        cookie = parse_cookie(f.read())
    if not sapisid(cookie):
        print('No SAPISID or __Secure-3PAPISID cookie for youtube.com in', cookie_path,
              '- export the cookies while signed in to www.youtube.com.')
        return
    visitor, version = web_session()
    log = ['signed-in fixtures, WEB clientVersion %s' % version]
    for name, ep, body in (
            ('home', 'browse', {'browseId': 'FEwhat_to_watch'}),
            ('subscriptions', 'browse', {'browseId': 'FEsubscriptions'}),
            ('channels', 'browse', {'browseId': 'FEchannels'}),
            ('history', 'browse', {'browseId': 'FEhistory'}),
            ('library', 'browse', {'browseId': 'FElibrary'}),
            ('you', 'browse', {'browseId': 'FEyou'}),
            ('playlists', 'browse', {'browseId': 'FEplaylist_aggregation'}),
            ('watch_later', 'browse', {'browseId': 'VLWL'}),
            ('liked', 'browse', {'browseId': 'VLLL'}),
            ('next', 'next', {'videoId': vid})):
        st, data = web_call(ep, body, visitor, version, cookie)
        try:
            j = json.loads(data.decode('utf-8'))
        except Exception:
            j = None
        out = data[:2000] if j is None else json.dumps(strip_private(j)).encode()
        state = ''
        if j is not None:
            lo = find_key(j.get('responseContext', {}), 'loggedOut')
            state = 'signed out!' if lo else ('signed in' if lo is False else '')
        with open(os.path.join(d, name + '.json'), 'wb') as f:
            f.write(no_ip(out))
        log.append('%-14s HTTP %s %8d bytes %s' % (name, st, len(out), state))
    with open(os.path.join(d, 'README.txt'), 'w') as f:
        f.write('\n'.join(log) + '\n')
    print('\n'.join(log))
    print('These files hold your own Home, subscriptions and history. Look them over before you send them.')


def no_ip(data):
    """Stream URLs carry the caller's IP address (ip=...); blank it before saving."""
    return re.sub(rb'([?&]ip=)[^&"\\]+', rb'\1x', data)


def find_key(o, key):
    """First value of key anywhere in a JSON tree (depth first)."""
    if isinstance(o, dict):
        if key in o:
            return o[key]
        o = list(o.values())
    if isinstance(o, list):
        for x in o:
            r = find_key(x, key)
            if r is not None:
                return r
    return None


def find_all(o, key, out):
    if isinstance(o, dict):
        for k, v in o.items():
            if k == key:
                out.append(v)
            find_all(v, key, out)
    elif isinstance(o, list):
        for x in o:
            find_all(x, key, out)
    return out


def fixtures(vid, outdir):
    d = os.path.join(outdir, 'fixtures')
    os.makedirs(d, exist_ok=True)
    visitor, version = web_session()
    log = ['visitor %s, WEB clientVersion %s' % ('yes' if visitor else 'NO', version)]

    def save(name, st, data):
        with open(os.path.join(d, name + '.json'), 'wb') as f:
            f.write(no_ip(data))
        log.append('%-22s HTTP %s %7d bytes' % (name, st, len(data)))
        try:
            return json.loads(data.decode('utf-8'))
        except Exception:
            return {}

    for name, bid in (('browse_home', 'FEwhat_to_watch'), ('browse_trending', 'FEtrending'),
                      ('browse_explore', 'FEexplore')):
        st, data = web_call('browse', {'browseId': bid}, visitor, version)
        save(name, st, data)
    st, data = web_call('search', {'query': 'nokia 808 pureview review'}, visitor, version)
    srch = save('search', st, data)
    tok = find_key(srch, 'continuationCommand')
    if tok and tok.get('token'):
        st, data = web_call('search', {'continuation': tok['token']}, visitor, version)
        save('search_more', st, data)
    st, _, data = http('https://suggestqueries-clients6.youtube.com/complete/search?client=youtube&ds=yt&hl=en&q=nokia%20808',
                       {'User-Agent': WEB_UA})
    save('suggest', st, data)
    st, data = web_call('next', {'videoId': vid}, visitor, version)
    nxt = save('next', st, data)
    # comments: the continuation of the comments section of the watch page
    ctoks = [t for t in find_all(nxt, 'continuationCommand', []) if isinstance(t, dict) and t.get('token')]
    for t in ctoks:
        st, data = web_call('next', {'continuation': t['token']}, visitor, version)
        if b'commentThreadRenderer' in data or b'commentEntityPayload' in data:
            save('comments', st, data)
            break
    # channel and playlist from the watch page
    owner = find_key(nxt, 'videoOwnerRenderer') or {}
    ch = find_key(owner, 'browseId')
    if ch:
        st, data = web_call('browse', {'browseId': ch}, visitor, version)
        save('channel', st, data)
        st, data = web_call('browse', {'browseId': ch, 'params': 'EgZ2aWRlb3PyBgQKAjoA'}, visitor, version)
        save('channel_videos', st, data)
    # a playlist: the first one a playlist search finds
    st, data = web_call('search', {'query': 'symbian phones', 'params': 'EgIQAw%3D%3D'}, visitor, version)
    pls = [x for x in find_all(save('search_playlists', st, data), 'playlistId', []) if isinstance(x, str)]
    if pls:
        st, data = web_call('browse', {'browseId': 'VL' + pls[0]}, visitor, version)
        save('playlist', st, data)
    with open(os.path.join(d, 'README.txt'), 'w') as f:
        f.write('\n'.join(log) + '\n')
    print('\n'.join(log))


def md(results):
    L = ['# RetroTube format probe', '', 'Run at %s UTC' % time.strftime('%Y-%m-%d %H:%M', time.gmtime()), '']
    for r in results:
        L.append('## Video %s' % r['video'])
        for c in r['clients']:
            L.append('### %s: HTTP %s, %s %s, HLS %s, expires %ss' % (
                c['client'], c['http'], c['status'], c.get('reason') or '', c['hls'], c['expires_s']))
            if c['sabr_only']:
                L.append('Only a SABR URL (no plain formats).')
            if c['formats']:
                L.append('| list | itag | kind | codecs | profile | res | fps | kbps | MB | url | H.264+AAC | range test |')
                L.append('|---|---|---|---|---|---|---|---|---|---|---|---|')
                for f in c['formats']:
                    rt = ' '.join('%dK:%s' % (x['offset'] // 1024, x['status']) for x in f.get('range', []))
                    L.append('| %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s | %s |' % (
                        f['list'], f['itag'], f['kind'], f['codecs'], f['profile'], f['res'], f['fps'] or '',
                        f['kbps'], f['size_mb'], f['url'], 'yes' if f['h264_aac'] else '', rt))
            if c['hls_variants']:
                L.append('')
                L.append('HLS variants: ' + '; '.join('%s %s %skbps audio=%s' % (
                    v['RESOLUTION'], v['CODECS'], int(v['BANDWIDTH'] or 0) // 1000, v['AUDIO']) for v in c['hls_variants']))
                L.append('HLS audio groups: ' + '; '.join('%s %s' % (a['GROUP-ID'], a['NAME']) for a in c['hls_audio']))
                L.append('HLS first segment: ' + c['hls_segment'])
            L.append('')
    return '\n'.join(L)


def main(argv):
    want_dl, vids = [], []
    if argv[:1] == ['--signed-in'] and len(argv) > 1:
        os.makedirs('probe_out', exist_ok=True)
        signed_in(argv[1], argv[2] if len(argv) > 2 else DEFAULT_VIDEOS[0], 'probe_out')
        return
    if argv[:1] == ['--fixtures']:
        os.makedirs('probe_out', exist_ok=True)
        fixtures(argv[1] if len(argv) > 1 else DEFAULT_VIDEOS[0], 'probe_out')
        return
    i = 0
    while i < len(argv):
        if argv[i] == '--download':
            want_dl = argv[i + 1].split(','); i += 2
        else:
            vids.append(argv[i]); i += 1
    vids = vids or DEFAULT_VIDEOS
    outdir = 'probe_out'
    os.makedirs(outdir, exist_ok=True)
    vis = visitor_data()
    print('visitor data:', 'yes' if vis else 'NO (requests go without it)')
    results = []
    for v in vids:
        print('probing', v, '...')
        results.append(probe(v, vis, want_dl, outdir))
    with open(os.path.join(outdir, 'report.json'), 'w') as f:
        json.dump(results, f, indent=1)
    with open(os.path.join(outdir, 'report.md'), 'w') as f:
        f.write(md(results))
    print('wrote', os.path.join(outdir, 'report.md'))


if __name__ == '__main__':
    main(sys.argv[1:])
