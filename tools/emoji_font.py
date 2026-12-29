"""Run tools/strike.ps1 first. Build a single 32 ppem bitmap font from packaged Twemoji."""
from pathlib import Path
import json,struct
from fontTools.fontBuilder import FontBuilder
from fontTools.ttLib.tables.DefaultTable import DefaultTable
from fontTools.ttLib import TTFont
files=sorted(Path('assets/emoji').glob('*.png'))
assert len(files)==4009
names=['.notdef']+['e%d'%i for i in range(len(files))]
chars={}; keys={}; data=bytearray(b'\x00\x03\x00\x00'); offsets=[]
for i,p in enumerate(files):
    key=''.join(chr(int(v,16)) for v in p.stem.split('-'))
    keys[key.replace('\ufe0f','')]=i
    chars[0xe800+i]=names[i+1]
    if len(key)==1 and ord(key)>127:chars[ord(key)]=names[i+1]
    png=(Path('build/strike')/p.name).read_bytes()
    assert struct.unpack('>II',png[16:24])==(32,32)
    offsets.append(len(data)-4)
    data+=struct.pack('>BBbbBI',32,32,0,26,32,len(png))+png
offsets.append(len(data)-4)
n=len(files)
sub=struct.pack('>HHI',1,17,4)+struct.pack('>%dI'%len(offsets),*offsets)
line=struct.pack('>bbB9b',26,-6,32,1,0,0,0,0,26,-6,0,0)
loc=struct.pack('>IIIIII',0x30000,1,56,8+len(sub),1,0)+line+bytes(12)+struct.pack('>HHBBBbHHI',1,n,32,32,32,1,1,n,8)+sub
f=FontBuilder(1024,isTTF=True)
f.setupGlyphOrder(names);f.setupCharacterMap(chars)
f.setupHorizontalMetrics({k:(1024,0) for k in names});f.setupHorizontalHeader(ascent=832,descent=-192)
f.setupNameTable(dict(familyName='BeepEmoji',styleName='Regular',uniqueFontIdentifier='BeepEmoji-1',fullName='BeepEmoji',psName='BeepEmoji',copyright='Twemoji by Twitter, Inc. and contributors, CC BY 4.0. Resized and mapped for NewBeep. https://github.com/jdecked/twemoji https://creativecommons.org/licenses/by/4.0/'))
f.setupOS2(sTypoAscender=832,sTypoDescender=-192,usWinAscent=832,usWinDescent=192)
f.setupPost(keepGlyphNames=False)
f.font['maxp'].tableVersion=0x5000;f.font['maxp'].numGlyphs=len(names)
for tag,raw in [('CBDT',bytes(data)),('CBLC',loc)]:
    tab=DefaultTable(tag);tab.data=raw;f.font[tag]=tab
out='assets/BeepEmoji.ttf';f.save(out)
check=TTFont(out);assert len(check['CBDT'].strikeData[0])==n
for i,p in enumerate(files):
    assert check['CBDT'].strikeData[0][check.getGlyphName(i+1)].imageData==(Path('build/strike')/p.name).read_bytes()
print('Checked',n,'bitmap glyphs',len(keys),'keys')
js=Path('assets/emojimap.js')
s=js.read_text('utf8')
pre=s[s.index('// Generated'):s.index('var EMOJI_MAP')]
js.write_text('.pragma library\n'+pre+'var files='+json.dumps([p.name for p in files])+';\nvar keys='+json.dumps(keys)+';\n'+Path('tools/emoji_display.js').read_text('utf8'),encoding='utf8')

import subprocess
subprocess.check_call(["node","tools/catalog.js"])
