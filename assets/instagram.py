import os, sys, ssl, urllib.request

url, out_prefix = sys.argv[1], sys.argv[2]

ctx = ssl.create_default_context(cafile=os.environ['SSL_CERT_FILE'])
ua = 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0 Safari/537.36'

# `pip install --user` inside a shell app (Term49) lands in THAT app's
# own private appdata sandbox -- confirmed on a real device to be
# invisible to a completely different app's (BBport's) child process,
# a BB10 OS-level restriction no PYTHONPATH trick can cross. This one
# extra shared directory is BOTH readable from any app (same tree
# BerryCore's own ffmpeg/python3 already live in, already proven
# readable from here) AND where the install instructions point pip's
# own --target at, so the two sides are guaranteed to agree.
sys.path.insert(0, '/accounts/1000/shared/misc/berrycore/pylib')

from urllib.parse import urlsplit
from html.parser import HTMLParser
class VideoPage(HTMLParser):
    def __init__(self):
        HTMLParser.__init__(self)
        self.video = None
    def handle_starttag(self, name, attrs):
        d = dict(attrs)
        if name == 'meta' and d.get('property') in ('og:video','og:video:url','og:video:secure_url'):
            self.video = d.get('content')
def public_media(link):
    p = urlsplit(link or '')
    return p.scheme == 'https' and any((p.hostname or '').endswith('.'+x) or p.hostname == x for x in ('cdninstagram.com','fbcdn.net','instagram.com'))
def fetch_page_video(link):
    page = VideoPage()
    req = urllib.request.Request(link, headers={'User-Agent':ua})
    with urllib.request.urlopen(req, context=ctx, timeout=9) as f:
        page.feed(f.read(1024*1024).decode('utf-8','replace'))
    if public_media(page.video):
        return [{'kind':'video','formats':[{'url':page.video}]}]
    return []
reel = len(sys.argv)>3 and sys.argv[3]=='reel'
target_host = urlsplit(url).hostname or ''
if urlsplit(url).scheme != 'https' or not (target_host=='instagram.com' or target_host.endswith('.instagram.com')):
    sys.exit(22)
missing = False
entries = []
try:
    from parth_dl import get_info
    info = get_info(url)
    if isinstance(info,dict):
        entries = info.get('entries') or [info]
    elif isinstance(info,list):
        entries = info
except ImportError:
    missing = True
except Exception:
    pass
entries = [e for e in entries if isinstance(e,dict)]
if reel:
    entries = [e for e in entries if e.get('kind') != 'image' and (e.get('formats') or e.get('url') or e.get('video_url'))]
    if not entries:
        try:
            entries = fetch_page_video(url)
        except Exception:
            pass
if not entries:
    sys.exit(21 if missing else 22)
print('NEWBEEP_COUNT=%d' % len(entries))

for i, entry in enumerate(entries):
    idx = i + 1
    kind = entry.get('kind') or 'image'
    formats = [f for f in (entry.get('formats') or []) if isinstance(f,dict) and f.get('url')]
    if entry.get('video_url') or entry.get('url'):
        formats.append({'url':entry.get('video_url') or entry.get('url')})
    def rank(f):
        try: width = int(f.get('width') or 0)
        except Exception: width = 0
        return (0 if f.get('vcodec','') != 'none' else 1,abs((width or 1080)-540))
    if reel: formats.sort(key=rank)
    try:
        resp = None
        for fmt in formats[:4]:
            item_url = fmt['url']
            if not public_media(item_url): continue
            try:
                req = urllib.request.Request(item_url, headers={'User-Agent':ua,'Referer':'https://www.instagram.com/'})
                resp = urllib.request.urlopen(req,context=ctx,timeout=15)
                data = resp.read(65536)
                ctype = resp.headers.get('Content-Type','').lower()
                if not data or 'text/' in ctype or (reel and data[4:8]!=b'ftyp'):
                    resp.close()
                    resp = None
                    continue
                break
            except Exception:
                if resp: resp.close()
                resp = None
        if resp is None: continue
        if reel or kind == 'video' or data[4:8]==b'ftyp' and 'video/' in ctype:
            ext = 'mp4'
        elif 'png' in ctype or data[:8] == b'\x89PNG\r\n\x1a\n':
            ext = 'png'
        elif 'heic' in ctype or 'heif' in ctype:
            ext = 'heic'
        else:
            ext = 'jpg'
        if not data: raise IOError('empty media')
        target = '%s_%02d.%s' % (out_prefix, idx, ext)
        total = 0
        try:
            with open(target + '.part', 'wb') as f:
                while data:
                    if total+len(data)>96*1024*1024: raise IOError('media too large')
                    total += f.write(data)
                    data = resp.read(65536)
            length = resp.headers.get('Content-Length')
            if length and total != int(length): raise IOError('incomplete media')
            os.replace(target + '.part', target)
        finally:
            resp.close()
            if os.path.exists(target + '.part'): os.unlink(target + '.part')
        w, h = fmt.get('width') or 0, fmt.get('height') or 0
        with open('%s_%02d.dims' % (out_prefix, idx), 'w') as f:
            f.write('%d %d' % (w, h))
        print('OK %d' % idx)
        if reel: break
    except Exception as e:
        print('FAIL %d' % idx)
