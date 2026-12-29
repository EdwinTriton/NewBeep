"""Original Ping Pocket display face. Each two hex digits describe one row."""
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen
from pathlib import Path
import re,ast
upper="""0e11111f111111 1e11111e11111e 0f10101010100f 1e11111111111e 1f10101e10101f 1f10101e101010 0f10101711110e 1111111f111111 07020202020207 0701010111110e 11121418141211 1010101010101f 111b1515111111 11191915131311 0e11111111110e 1e11111e101010 0e11111115120d 1e11111e141211 0f10100e01011e 1f040404040404 1111111111110e 11111111110a04 1111111515150a 11110a040a1111 11110a04040404 1f01020408101f"""
lower="""00000e010f110f 10101e1111111e 00000f1010100f 01010f1111110f 00000e111f100f 0304040f040404 00000f11110f010e 10101e11111111 01000101010101 020002020202020c 101011121c1211 02020202020201 00001a15151515 00001e11111111 00000e1111110e 00001e11111e1010 00000f11110f0101 00000b0c080808 00000f100e011e 04040f04040403 0000111111110f 00001111110a04 0000111115150a 0000110a040a11 00001111110f010e 00001f0204081f"""
nums="""0e11131519110e 02060202020207 0e11010204081f 1e01010e01011e 02060a121f0202 1f101e0101110e 0e10101e11110e 1f010204080808 0e11110e11110e 0e11110f01010e"""
maps=dict(zip('ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789',(upper+' '+lower+' '+nums).split()))
maps.update({' ':'00','.':'00000000000001',',':'0000000000020204',"'":'020204','?':'0e110102040004','!':'01010101010001','+':'0004041f040400','&':'0c12140815120d','%':'19190204081313','\u2661':'0036494141221408'})
lines=re.findall(r'^\s*(".*?"),?$',Path('src/applicationui.cpp').read_text('utf8').split('static const char *const lines[] = {')[1].split('};')[0],re.M)
assert len(lines)==26
for line in lines:assert not set(ast.literal_eval('b'+line).decode())-maps.keys(),line
glyphs={};metrics={};cmap={}
for ch,pattern in [('', '1f11111111111f')]+list(maps.items()):
    name='uni%04X'%ord(ch) if ch else '.notdef'
    if ch:cmap[ord(ch)]=name
    rows=bytes.fromhex(pattern)
    w=max(v.bit_length() for v in rows)
    pen=TTGlyphPen(None)
    for i,row in enumerate(rows):
        for m in re.finditer('1+',format(row,'0%db'%max(w,1))):
            x=m.start()*100;y=(6-i)*100;right=m.end()*100
            pen.moveTo((x,y));pen.lineTo((x,y+100));pen.lineTo((right,y+100));pen.lineTo((right,y));pen.closePath()
    glyphs[name]=pen.glyph();metrics[name]=((w+1)*100 if w else 300,0)
fb=FontBuilder(1000,isTTF=True)
fb.setupGlyphOrder(list(glyphs));fb.setupCharacterMap(cmap)
fb.setupGlyf(glyphs);fb.setupHorizontalMetrics(metrics);fb.setupHorizontalHeader(ascent=800,descent=-200)
fb.setupNameTable(dict(familyName='Ping Pocket',styleName='Regular',fullName='Ping Pocket Regular',psName='PingPocket-Regular',uniqueFontIdentifier='NewBeep-PingPocket-1'))
fb.setupOS2(sTypoAscender=800,sTypoDescender=-200,usWinAscent=800,usWinDescent=200,sxHeight=500,sCapHeight=700)
fb.setupPost();fb.save('assets/PingPocket.ttf')
print('All 26 captions covered')
