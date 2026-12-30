#!/usr/bin/env python3
"""A pretend Jellyfin server with invented films, for Jelly5's tests. Any user name; password: jelly.
python3 server.py [port] [log file]"""
import hashlib, io, json, math, os, random, re, subprocess, sys, tempfile, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, unquote, urlparse
from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FONT = os.path.join(HERE, '../../app/assets/fonts/Inter-Bold.ttf')
LOG = open(sys.argv[2], 'w', buffering=1) if len(sys.argv) > 2 else sys.stdout
T = 10_000_000
FILMS = """Night Tide|Drama,Mystery|8.4|2024|A lighthouse keeper starts receiving signals from a ship that sank forty years ago.
The Glass Orchard|Fantasy,Adventure|7.9|2025|Two sisters inherit an orchard where every tree grows a memory.
Copper Sky|Western,Drama|7.2|2022|A surveyor and a thief cross a desert that keeps redrawing its own map.
Paper Moons|Comedy,Romance|6.8|2023|Rival kite makers are forced to share a workshop for one long summer.
Signal Lost|Thriller,Science Fiction|7.6|2026|The last radio operator on a drifting station hears her own voice answer.
Red Harvest Road|Crime,Thriller|7.4|2021|A lorry driver finds something in the back that everyone wants returned.
Winter Garden|Family,Animation|8.1|2024|A shy gardener teaches a snow fox to look after the spring.
The Long Platform|Mystery|7.0|2020|Nobody at the last station remembers buying a ticket.
Saltwater Kings|Adventure,Action|6.9|2025|Three brothers race a storm to reach a harbour that may not exist.
Quiet Machines|Science Fiction|7.8|2023|A repairman discovers the robots have been leaving each other letters.
Low Orbit|Science Fiction,Action|6.5|2022|A salvage crew gets one pass to catch a falling satellite.
Marigold Street|Drama,Romance|7.3|2019|A street of shopkeepers plans a wedding nobody has agreed to.
The Borrowed Hour|Fantasy,Drama|7.7|2026|A clockmaker lends out time and wants it all back by midnight.
Echo Valley Run|Action|6.4|2024|One bridge, one engine, and eleven minutes to get everyone across.""".split('\n')
SHOWS = """Harbour Lights|Crime,Drama|8.6|2023|A detective returns to the fishing town she left, and to the case that made her leave.
Station Nine|Science Fiction,Drama|8.2|2025|The crew of a deep sea lab lose contact with the surface.
The Baker's Dozen|Comedy|7.5|2022|Thirteen flatmates, one oven.
Northbound|Adventure,Documentary|7.9|2024|Six strangers walk the length of a country in winter.""".split('\n')

def iid(s): return hashlib.md5(s.encode()).hexdigest()
def hue(s): return int(iid(s)[:4], 16) % 360
def hsv(h, s, v): return tuple(Image.new('HSV', (1, 1), (int(h % 360 * 255 / 360), int(s * 255), int(v * 255))).convert('RGB').getpixel((0, 0)))
B83 = '0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz#$%*+,-.:;=?@[]^_{|}~'
def blur(name):   # a one-colour BlurHash
    r, g, b = hsv(hue(name), .6, .35); v = r << 16 | g << 8 | b
    return '00' + ''.join(B83[v // 83 ** i % 83] for i in (3, 2, 1, 0))

items, order, lock, state = {}, [], threading.Lock(), {'fail': False, 'stops': []}
def add(name, kind, line=None, **k):
    it = dict(Id=iid(kind + name + str(k.get('SeriesId', '')) + str(k.get('ParentIndexNumber', '')) + str(k.get('AlbumId', ''))), Name=name, SortName=name.lower(), Type=kind,
              UserData=dict(PlaybackPositionTicks=0, Played=False, IsFavorite=False, UnplayedItemCount=0))
    if line:
        _, g, r, y, o = line.split('|')
        it.update(Genres=g.split(','), CommunityRating=float(r), ProductionYear=int(y), Overview=o, OfficialRating='12A',
                  BackdropImageTags=['b'], ImageTags=dict(Primary='p', Logo='l', Thumb='t'),
                  ImageBlurHashes=dict(Primary={'p': blur(name)}, Backdrop={'b': blur(name)}, Thumb={'t': blur(name)}))
    it.update(k); items[it['Id']] = it; order.append(it['Id']); return it
LIBS = [add(n, 'CollectionFolder', CollectionType=t) for n, t in (('Films', 'movies'), ('TV', 'tvshows'), ('Music', 'music'))]
for l in FILMS: add(l.split('|')[0], 'Movie', l, RunTimeTicks=int((95 + hue(l) % 50) * 60 * T), ParentId=LIBS[0]['Id'])
for l in SHOWS:
    n = l.split('|')[0]; s = add(n, 'Series', l, ParentId=LIBS[1]['Id'], ChildCount=2)
    s['UserData']['UnplayedItemCount'] = 11
    for sn in (1, 2):
        se = add(f'Season {sn}', 'Season', SeriesId=s['Id'], SeriesName=n, IndexNumber=sn, ParentIndexNumber=sn, ImageTags=dict(Primary='p'), Look=n)
        for e, t in enumerate(('The Return', 'Slack Water', 'A Light Left On', 'Low Water', 'The Slip', 'Undertow'), 1):
            add(t, 'Episode', SeriesId=s['Id'], SeriesName=n, SeasonId=se['Id'], SeasonName=se['Name'], IndexNumber=e, ParentIndexNumber=sn, RunTimeTicks=int((41 + e) * 60 * T),
                Overview='Old friends compare notes, and one of them has left something out.', ImageTags=dict(Primary='p'), SeriesPrimaryImageTag='p', ParentBackdropItemId=s['Id'],
                ParentBackdropImageTags=['b'], ParentLogoItemId=s['Id'], ParentLogoImageTag='l', Look=n + str(e + 6 * sn), ImageBlurHashes=dict(Primary={'p': blur(n)}))
for a, n in (('Vera Holm', 'Small Hours'), ('The Tin Foxes', 'Hello Weather'), ('Orla Quay', 'Tidelines')):
    ar = add(a, 'MusicArtist', ImageTags=dict(Primary='p')); al = add(n, 'MusicAlbum', AlbumArtist=a, AlbumArtists=[dict(Id=ar['Id'], Name=a)], ProductionYear=2024, ImageTags=dict(Primary='p'), ParentId=LIBS[2]['Id'], ImageBlurHashes=dict(Primary={'p': blur(n)}))
    for i, t in enumerate(('First Light', 'Kettle', 'Paper Boats', 'Long Way Round', 'Last Bus'), 1):
        add(t, 'Audio', AlbumId=al['Id'], Album=n, AlbumArtist=a, Artists=[a], AlbumPrimaryImageTag='p', IndexNumber=i, RunTimeTicks=T * 60)
by = lambda *k: [items[i] for i in order if items[i]['Type'] in k]
def named(kind, name): return next(i for i in by(kind) if i['Name'] == name)
def watched(it, pct): it['UserData'].update(PlaybackPositionTicks=int(it['RunTimeTicks'] * pct / 100), PlayedPercentage=pct)
watched(named('Movie', 'Copper Sky'), 38); watched(named('Movie', 'Winter Garden'), 71); watched(by('Episode')[3], 22)

# Live TV: invented channels and a week of invented programmes
CHANNELS = [add(n, 'TvChannel', ChannelNumber=str(101 + i), ImageTags=dict(Primary='p')) for i, n in enumerate(('North One', 'North Two', 'Tide TV', 'Kestrel Sport', 'Newsroom 24', 'Little Fox', 'Cinema Lane', 'Ridge', 'Harbour Radio TV', 'Meadow', 'Channel Nine and a Half', 'Late'))]
SHOWN = (('The Morning Ferry', {}), ('Kestrel Cup: Rovers v Harbour', dict(IsSports=True, IsLive=True)), ('News at the Hour', dict(IsNews=True)), ('Copper Sky', dict(IsMovie=True)), ('Fox and Friend', dict(IsKids=True, IsSeries=True, EpisodeTitle='The Snow Day')), ('A Very Long Programme Title That Does Not Fit Anywhere', dict(IsSeries=True)), ('Garden Doctors', dict(IsSeries=True, IsNew=True)))
TIMERS = {}
iso = lambda t: time.strftime('%Y-%m-%dT%H:%M:%S.0000000Z', time.gmtime(t))
def programmes(ch, a, b):
    k = int(ch['ChannelNumber']); t = int(a // 86400) * 86400 - 7200; out = []
    while t < b:
        n = random.Random(f'{k}/{t}'); d = n.choice((15, 30, 30, 45, 60, 110)) * 60; name, more = SHOWN[n.randrange(len(SHOWN))]
        if t + d > a:
            i = iid(f'prog{k}/{t}'); out.append(dict(Id=i, Type='Program', Name=name, ChannelId=ch['Id'], ChannelName=ch['Name'], StartDate=iso(t), EndDate=iso(t + d), ImageTags=dict(Primary='p'), Overview='An invented programme, with an invented story that goes on for long enough to take two lines and then some more.', **more))
            if i in TIMERS: out[-1]['TimerId'] = 't' + i
            items.setdefault(i, dict(Id=i, Name=name, Type='Program', Look=name))
        t += d
    return out
def when(t): return time.mktime(time.strptime(t[:19], '%Y-%m-%dT%H:%M:%S')) - time.timezone

def art(it, kind, w):
    name = it.get('Look', it['Name']); h, rnd = hue(name), random.Random(name)
    W, H = {'Primary': (400, 600), 'Backdrop': (1280, 720), 'Thumb': (640, 360), 'Logo': (800, 240)}[kind]
    if kind == 'Primary' and it['Type'] in ('Episode', 'CollectionFolder', 'Program', 'TvChannel'): W, H = 640, 360
    if kind == 'Primary' and it['Type'] in ('MusicAlbum', 'Audio', 'MusicArtist', 'Person'): W, H = 500, 500
    out = io.BytesIO()
    if kind == 'Logo':
        f = ImageFont.truetype(FONT, 110); im = Image.new('RGBA', (1400, 200)); ImageDraw.Draw(im).text((10, 20), name, font=f, fill=hsv(h + 40, .25, 1) + (255,))
        im.crop(im.getbbox()).save(out, 'PNG'); return out.getvalue(), 'image/png'
    im = Image.new('RGB', (W, H)); d = ImageDraw.Draw(im)
    for y in range(H): d.line((0, y, W, y), fill=hsv(h + 50 * y / H, .65, .18 + .5 * y / H))
    r = H * .2; cx, cy = W * rnd.uniform(.55, .8), H * rnd.uniform(.25, .45); d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=hsv(h + 180, .35, .95))
    for k in range(4):
        base, ph = H * (.55 + .12 * k), rnd.uniform(0, 6); amp = H * .07
        d.polygon([(0, H)] + [(x, base + amp * math.sin(x / W * (3 + 2 * k) + ph) + amp * .4 * math.sin(x / W * 17 + ph)) for x in range(0, W + 8, 8)] + [(W, H)], fill=hsv(h + 20 * k, .6, .36 - .08 * k))
    if kind == 'Primary' and H > W:
        size = 60; words = name.split(); f = ImageFont.truetype(FONT, size)
        while max(f.getlength(x) for x in words) > W - 40: size -= 4; f = ImageFont.truetype(FONT, size)
        for i, x in enumerate(words): d.text((24, H - 30 - (len(words) - i) * size * 1.05), x, font=f, fill='white')
    if w and w < W: im = im.resize((w, H * w // W))
    im.save(out, 'JPEG', quality=88); return out.getvalue(), 'image/jpeg'

TMP = tempfile.mkdtemp()
def make_media():
    film, song, srt = TMP + '/film.mkv', TMP + '/song.mp3', TMP + '/a.srt'
    stamp = lambda s: f'{s//3600:02}:{s//60%60:02}:{s%60:02},000'
    open(srt, 'w').write(''.join(f'{i+1}\n{stamp(i*4)} --> {stamp(i*4+3)}\nThis is line {i+1} of the test film.\n\n' for i in range(45)))
    meta = TMP + '/m'; open(meta, 'w').write(';FFMETADATA1\n' + ''.join(f'[CHAPTER]\nTIMEBASE=1/1\nSTART={i*30}\nEND={i*30+30}\ntitle=Part {i+1}\n' for i in range(6)))
    import shutil
    tool = shutil.which('ffmpeg')
    if not tool:
        import imageio_ffmpeg; tool = imageio_ffmpeg.get_ffmpeg_exe()
    q = [tool, '-v', 'error', '-y']
    subprocess.run(q + ['-f', 'lavfi', '-i', 'testsrc2=s=1280x720:r=24:d=180', '-f', 'lavfi', '-i', 'sine=f=330:d=180', '-f', 'lavfi', '-i', 'sine=f=440:d=180', '-i', srt, '-i', meta,
        '-map', '0', '-map', '1', '-map', '2', '-map', '3', '-map_metadata', '4', '-c:v', 'libx264', '-preset', 'ultrafast', '-crf', '30', '-g', '48', '-c:a', 'aac', '-b:a', '64k', '-c:s', 'srt',
        '-metadata:s:a:0', 'language=eng', '-metadata:s:a:1', 'language=nor', '-metadata:s:s:0', 'language=eng', film], check=True)
    subprocess.run(q + ['-f', 'lavfi', '-i', 'sine=f=392:d=60', '-b:a', '96k', song], check=True)
    return film, song
FILM, SONG = make_media()
STREAMS = [dict(Index=0, Type='Video', Codec='h264', Width=1280, Height=720, VideoRange='SDR', VideoRangeType='SDR', DisplayTitle='720p H264 SDR'),
           dict(Index=1, Type='Audio', Codec='aac', Language='eng', Channels=1, IsDefault=True, DisplayTitle='English - AAC'), dict(Index=2, Type='Audio', Codec='aac', Language='nor', Channels=1, DisplayTitle='Norwegian - AAC'),
           dict(Index=3, Type='Subtitle', Codec='subrip', Language='eng', IsTextSubtitleStream=True, DeliveryMethod='Embed', DisplayTitle='English - SUBRIP')]
def sheet():
    im = Image.new('RGB', (3200, 1800)); d = ImageDraw.Draw(im); f = ImageFont.truetype(FONT, 60)
    for i in range(100):
        x, y = i % 10 * 320, i // 10 * 180; d.rectangle((x, y, x + 320, y + 180), fill=hsv(i * 9, .5, .5)); d.text((x + 110, y + 55), str(i), font=f, fill='white')
    o = io.BytesIO(); im.save(o, 'JPEG'); return o.getvalue()

class H(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self, *a): pass
    def out(self, body, kind='application/json', code=200, extra={}):
        if not isinstance(body, bytes): body = json.dumps(body).encode()
        self.send_response(code); self.send_header('Content-Type', kind); self.send_header('Content-Length', str(len(body)))
        for k, v in extra.items(): self.send_header(k, v)
        self.end_headers()
        if self.command != 'HEAD': self.wfile.write(body)
    def file(self, path):
        n = os.path.getsize(path); a, b = 0, n - 1; m = re.match(r'bytes=(\d+)-(\d*)', self.headers.get('Range', ''))
        if m: a = int(m[1]); b = int(m[2]) if m[2] else b
        self.send_response(206 if m else 200); self.send_header('Content-Length', str(b - a + 1)); self.send_header('Accept-Ranges', 'bytes'); self.send_header('Content-Type', 'video/x-matroska' if path.endswith('mkv') else 'audio/mpeg')
        if m: self.send_header('Content-Range', f'bytes {a}-{b}/{n}')
        self.end_headers()
        with open(path, 'rb') as f:
            f.seek(a); left = b - a + 1
            while left > 0:
                c = f.read(min(65536, left)); self.wfile.write(c); left -= len(c)
    def list(self, l, q):
        n = len(l); s = int(q.get('startindex', 0)); k = int(q.get('limit', 10 ** 6)); return self.out(dict(Items=l[s:s + k], TotalRecordCount=n))
    def do_POST(self): self.go()
    def do_DELETE(self): self.go()
    def do_HEAD(self): self.go()
    def do_GET(self): self.go()
    def go(self):
        try: self.route()
        except (BrokenPipeError, ConnectionResetError): self.close_connection = True
    def route(self):
        u = urlparse(self.path); p = u.path; q = {k.lower(): v[0] for k, v in parse_qs(u.query).items()}
        body = self.rfile.read(int(self.headers.get('Content-Length') or 0)); j = json.loads(body) if body[:1] == b'{' else {}
        seg = p.strip('/').split('/'); m = self.command
        if '/Images/' not in p: LOG.write(f'{m} {p} {json.dumps(q) if m == "GET" else body.decode()[:300]}\n')
        if state['fail'] and '/Videos/' not in p: self.close_connection = True; return
        me = dict(Id='u1', Name=state.get('user', 'Jamal'), Configuration=dict(AudioLanguagePreference='eng', SubtitleLanguagePreference='eng', SubtitleMode='Default', EnableNextEpisodeAutoPlay=True, HidePlayedInLatest=True), Policy=dict(EnableLiveTvAccess=True, EnableLiveTvManagement=True, IsAdministrator=True))
        if p == '/System/Info/Public': return self.out(dict(ServerName='Test Server', Version='10.11.0', Id='srv1', ProductName='Jellyfin Server'))
        if p == '/Users/Public': return self.out([])
        if p == '/QuickConnect/Enabled': return self.out(True)
        if p == '/QuickConnect/Initiate': return self.out(dict(Code='418204', Secret='s'))
        if p == '/QuickConnect/Authorize': return self.out(True)
        if p == '/QuickConnect/Connect': return self.out(dict(Authenticated=False))
        if p == '/Users/AuthenticateByName':
            if j.get('Pw') != 'jelly': return self.out({}, code=401)
            state['user'] = j['Username']; me['Name'] = j['Username']; return self.out(dict(AccessToken='tok', User=me))
        if p == '/Users/Me': return self.out(me)
        if p == '/UserViews': return self.list(LIBS, q)
        if p == '/UserItems/Resume': return self.list(sorted((i for i in by('Movie', 'Episode') if i['UserData']['PlaybackPositionTicks'] > 0 and q.get('parentid', '') in ('', i.get('ParentId'), i.get('SeriesId'))), key=lambda i: -i['UserData'].get('At', 0)), q)
        if p == '/Shows/NextUp': return self.list([e for e in by('Episode') if e['IndexNumber'] == 1 and e['ParentIndexNumber'] == 1 and q.get('seriesid', e['SeriesId']) == e['SeriesId']], q)
        if p == '/Items/Latest':
            t = items[q['parentid']]['CollectionType']; return self.out({'movies': by('Movie')[::-1], 'tvshows': by('Series'), 'music': by('MusicAlbum')}[t][:int(q.get('limit', 16))])
        if p == '/LiveTv/Info': return self.out(dict(IsEnabled=True, EnabledUsers=['u1']))
        if p == '/LiveTv/Channels': return self.list(CHANNELS, q)
        if p == '/LiveTv/Programs': return self.list([x for c in CHANNELS if c['Id'] in q['channelids'] for x in programmes(c, when(q['minenddate']), when(q['maxstartdate']))], {})
        if p == '/LiveTv/Recordings': return self.list([], q)
        if p == '/LiveTv/Timers' and m == 'GET': return self.out(dict(Items=[dict(Id='t' + i, Status='New', ProgramInfo=x) for i, x in TIMERS.items()]))
        if p == '/LiveTv/Timers/Defaults':
            now = time.time(); x = next((x for c in CHANNELS for x in programmes(c, now, now + 9 * 86400) if x['Id'] == q['programid']), {}); return self.out(dict(ProgramId=q['programid'], ProgramInfo=x))
        if p == '/LiveTv/Timers': TIMERS[j['ProgramId']] = j.get('ProgramInfo', {}); return self.out(b'', code=204)
        if p.startswith('/LiveTv/Timers/'): TIMERS.pop(seg[2][1:], 0); return self.out(b'', code=204)
        if p == '/SyncPlay/List': return self.out([dict(GroupId='g1', GroupName="Orla's group", State='Idle', Participants=['Orla', 'Tobias'])])
        if p.startswith('/SyncPlay/'): return self.out(b'', code=204)
        if p == '/Genres': return self.list([dict(Id=iid(g), Name=g, Type='Genre') for g in sorted({g for i in by('Movie', 'Series') for g in i['Genres']})], q)
        if p == '/Movies/Recommendations': return self.out([dict(BaselineItemName='Night Tide', RecommendationType='SimilarToRecentlyPlayed', Items=by('Movie')[4:12])])
        if p == '/Artists/AlbumArtists': return self.list(by('MusicArtist'), q)
        if p == '/Items':
            if 'ids' in q: return self.list([items[i] for i in q['ids'].split(',') if i in items], q)
            l = by(*q['includeitemtypes'].split(',')) if 'includeitemtypes' in q else [items[i] for i in order]
            if 'searchterm' in q: l = [i for i in l if q['searchterm'].lower() in i['Name'].lower()]
            if q.get('albumids') or (q.get('parentid') in items and items[q['parentid']]['Type'] == 'MusicAlbum'): l = [i for i in by('Audio') if i['AlbumId'] == (q.get('albumids') or q['parentid'])]
            if 'genres' in q: l = [i for i in l if q['genres'] in i.get('Genres', [])]
            if 'isfavorite' in q or 'IsFavorite' in q.get('filters', ''): l = [i for i in l if i['UserData']['IsFavorite']]
            if 'namelessthan' in q: l = [i for i in l if i['SortName'] < q['namelessthan'].lower()]
            if q.get('sortby', '').startswith('SortName'): l = sorted(l, key=lambda i: i['SortName'], reverse=q.get('sortorder') == 'Descending')
            return self.list(l, q)
        if p.startswith('/DisplayPreferences'): return self.out(dict(CustomPrefs={}))
        if p.startswith('/MediaSegments/'): return self.out(dict(Items=[dict(Type='Intro', StartTicks=8 * T, EndTicks=40 * T), dict(Type='Outro', StartTicks=165 * T, EndTicks=179 * T)]))
        if p.startswith('/Sessions/Playing'):
            it = items.get(j.get('ItemId'))
            if it and p.endswith('Stopped'):
                it['UserData'].update(PlaybackPositionTicks=j.get('PositionTicks', 0), PlayedPercentage=j.get('PositionTicks', 0) / (180 * T) * 100, At=time.time())
            return self.out(b'', code=204)
        if len(seg) == 2 and seg[0] == 'control': state['fail'] = seg[1] == 'down'; return self.out({})
        if seg[0] in ('UserPlayedItems', 'UserFavoriteItems'):
            it = items[seg[1]]; it['UserData']['Played' if 'Played' in seg[0] else 'IsFavorite'] = m == 'POST'; return self.out(it['UserData'])
        if seg[0] in ('Videos', 'Audio') and 'Trickplay' in seg: return self.out(sheet(), 'image/jpeg')
        if seg[0] in ('Videos', 'Audio') and len(seg) > 1: return self.file(SONG if items.get(seg[1], {}).get('Type') == 'Audio' else FILM)
        if seg[0] == 'Shows':
            sid = seg[1]
            if seg[2] == 'Seasons': return self.list([i for i in by('Season') if i['SeriesId'] == sid], q)
            return self.list([i for i in by('Episode') if i['SeriesId'] == sid and q.get('seasonid', i['SeasonId']) == i['SeasonId']], q)
        if seg[0] == 'Items' and len(seg) >= 2 and seg[1] in items or (seg[0] == 'Items' and 'Images' in seg):
            it = items.get(seg[1]) or dict(Name=seg[1], Type='Person')
            if 'Images' in seg:
                b, k = art(it, seg[3], int(q.get('maxwidth') or q.get('fillwidth') or q.get('width') or 0)); return self.out(b, k)
            if len(seg) == 2:
                film = it['Type'] in ('Movie', 'Episode')
                return self.out(dict(it, People=[dict(Id=iid(n), Name=n, Role=r, Type='Actor', PrimaryImageTag='p') for n, r in (('Mara Ellison', 'Ines'), ('Tobias Wren', 'The Keeper'), ('June Okafor', 'Captain Vale'), ('Petra Lund', 'Sol'), ('Idris Kane', 'Radio Voice'))],
                    Taglines=['Some lights are warnings.'], Studios=[dict(Name='Harbour Pictures')], MediaStreams=STREAMS if film else [], MediaSources=[dict(Id=it['Id'], Name='720p', MediaStreams=STREAMS)] if film else [],
                    Chapters=[dict(StartPositionTicks=i * 30 * T, Name=f'Part {i+1}') for i in range(6)], Trickplay={it['Id']: {'320': dict(Width=320, Height=180, TileWidth=10, TileHeight=10, ThumbnailCount=90, Interval=2000)}}))
            if seg[2] == 'PlaybackInfo':
                state['pi'] = j; a = it['Type'] == 'Audio'
                return self.out(dict(PlaySessionId='ps', MediaSources=[dict(Id=it['Id'], Name='720p', Container='mp3' if a else 'mkv', Bitrate=900000, SupportsDirectPlay=True, DefaultAudioStreamIndex=0 if a else 1, MediaStreams=[dict(Index=0, Type='Audio', Codec='mp3')] if a else STREAMS)]))
            if seg[2] == 'Similar': return self.list([i for i in by(it['Type']) if i is not it], q)
            if seg[2] in ('SpecialFeatures', 'LocalTrailers'): return self.out([])
            if seg[2] == 'InstantMix': return self.list(by('Audio'), q)
            if seg[2] == 'ThemeSongs': return self.list([], q)
        return self.out({}, code=404)
# A pretend Seerr on 5055: the same films and shows, and some nobody has.
WISH = [l.split('|') for l in FILMS + SHOWS]
def wished(i, full=False):
    n, g, r, y, o = WISH[i]; tv = i >= len(FILMS); asked = i in ASKED
    d = dict(id=i + 1, mediaType='tv' if tv else 'movie', title=n, name=n, overview=o, voteAverage=float(r), releaseDate=y + '-05-01', firstAirDate=y + '-05-01', posterPath=f'/{i}.jpg', backdropPath=f'/{i}.jpg', genreIds=[1])
    if asked: d['mediaInfo'] = dict(status=2, hasActiveRequest=True, requests=[dict(id=i + 1, status=1, requestedBy=dict(id=7), seasons=[])])
    if full: d.update(tagline='Some lights are warnings.', runtime=112, episodeRunTime=[45], genres=[dict(id=1, name=x) for x in g.split(',')], credits=dict(cast=[dict(name=x) for x in ('Mara Ellison', 'Tobias Wren', 'June Okafor')]),
        relatedVideos=[dict(name='Trailer', type='Trailer', site='YouTube', key='abc', url='https://www.youtube.com/watch?v=abc', size=1080)], externalIds=dict(tvdbId=5), seasons=[dict(seasonNumber=k, name=f'Season {k}', episodeCount=6) for k in range(1, 12)])
    return d
ASKED = set()
class Seerr(H):
    def route(self):
        u = urlparse(self.path); p = u.path; m = self.command; body = self.rfile.read(int(self.headers.get('Content-Length') or 0))
        LOG.write(f'SEERR {m} {p} {body.decode()[:300]}\n')
        if p.startswith('/imageproxy') or p.endswith('.jpg'):
            i = int(re.search(r'(\d+)\.jpg', p)[1]); return self.out(*art(dict(Name=WISH[i][0], Type='Movie'), 'Backdrop' if 'original' in p or 'w1280' in p or 'w780' in p else 'Primary', 0))
        p = p.replace('/api/v1', ''); page = lambda l: self.out(dict(page=1, totalPages=1, totalResults=len(l), results=l)); every = range(len(WISH)); user = dict(id=7, displayName='Jamal', permissions=2)
        cookie = {'Set-Cookie': 'connect.sid=abc; Path=/; HttpOnly'}
        if p == '/status': return self.out(dict(version='2.0.0'))
        if p == '/settings/public': return self.out(dict(applicationTitle='Seerr', mediaServerType=2, partialRequestsEnabled=True, initialized=True))
        if p.startswith('/auth/jellyfin/quickconnect/initiate'): return self.out(dict(code='123456', secret='s'))
        if p.startswith('/auth/jellyfin/quickconnect/check'): return self.out(dict(authenticated=True))
        if p.startswith('/auth/'): return self.out(user, extra=cookie)
        if p == '/discover/trending': return page([wished(i) for i in every])
        if p == '/search': return page([wished(i) for i in every if parse_qs(u.query)['query'][0].lower() in WISH[i][0].lower()])
        if p.startswith('/discover/'): return page([wished(i) for i in every if (i >= len(FILMS)) == p.startswith('/discover/tv')])
        if re.match(r'/(movie|tv)/\d+$', p): return self.out(wished(int(p.split('/')[2]) - 1, True))
        if re.match(r'/(movie|tv)/\d+/', p): return page([wished(i) for i in every if (i >= len(FILMS)) == p.startswith('/tv')])
        if p.startswith('/genres/'): return self.out([dict(id=1, name='Drama')])
        if p in ('/service/radarr', '/service/sonarr'): return self.out([dict(id=0, name='Main', isDefault=True, activeProfileId=2, activeDirectory='/films')])
        if p.startswith('/service/'): return self.out(dict(server=dict(id=0, name='Main', isDefault=True, activeProfileId=2, activeDirectory='/films'), profiles=[dict(id=1, name='Any'), dict(id=2, name='HD-1080p')], rootFolders=[dict(id=1, path='/films', freeSpace=9 * 10 ** 11)]))
        if p.endswith('/quota'): return self.out(dict(movie=dict(limit=0, used=0), tv=dict(limit=0, used=0)))
        if p.endswith('/requests'): return self.out(dict(results=[dict(id=i + 1, type='movie', status=1, media=dict(tmdbId=i + 1, mediaType='movie', status=2)) for i in ASKED if i < len(FILMS)]))
        if p == '/request': i = json.loads(body)['mediaId'] - 1; ASKED.add(i); return self.out(dict(id=i + 1, status=1, media=dict(status=2)), code=201)
        if p.startswith('/request/'): ASKED.discard(int(p.split('/')[2]) - 1); return self.out(b'', code=204)
        return self.out({}, code=404)
port = int(sys.argv[1]) if len(sys.argv) > 1 else 8096
print('ready on', port, flush=True)
threading.Thread(target=ThreadingHTTPServer(('0.0.0.0', 5055), Seerr).serve_forever, daemon=True).start()
ThreadingHTTPServer(('0.0.0.0', port), H).serve_forever()
