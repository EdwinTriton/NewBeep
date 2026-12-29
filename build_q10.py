from pathlib import Path as P
import subprocess as sp, concurrent.futures as cf,os
H='C:/bbndk_api/host_10_3_1_12/win32/x86'
T='C:/bbndk_api/target_10_3_1_995/qnx6'
A='C:/devkitPro/devkitARM/bin/arm-none-eabi-'
I=T+'/usr/include'
G=H+'/usr/lib/gcc/arm-unknown-nto-qnx8.0.0eabi/4.8.3'
L=T+'/armle-v7/lib'
U=T+'/armle-v7/usr/lib'
B=P('build')
B.mkdir(exist_ok=True)
import json
palettes=json.loads(P('design/themes.json').read_text('utf8'))
assert len(palettes)==5 and all(p.keys()==palettes[0].keys() for p in palettes)
import xml.etree.ElementTree as ET
descriptor=ET.parse('bar-descriptor.xml')
version=descriptor.findtext('{*}versionNumber')+'.'+descriptor.findtext('{*}buildId')
table='    m_palette["buildVersion"] = QString::fromLatin1("%s");\n' % version
for key in palettes[0]:
 values=', '.join(json.dumps(p[key]) for p in palettes)
 table+='    { static const char *const values[] = {%s}; m_palette["%s"] = QString::fromLatin1(values[m_logoColor]); }\n' % (values,key)
inc=B/'theme_data.inc'
if not inc.exists() or inc.read_text('utf8')!=table: inc.write_text(table,'utf8')
os.environ.update(QNX_HOST=H,QNX_TARGET=T)
flags='-std=gnu++98 -mcpu=cortex-a9 -mfpu=vfpv3-d16 -mfloat-abi=softfp -mthumb -fno-short-enums -fPIC -Os -fstack-protector-strong -nostdinc -nostdinc++ -D__QNX__ -D__QNXNTO__ -D__ARM__ -D__ARMEL__ -D__LITTLEENDIAN__ -D__unix__ -D__unix -D_REENTRANT -DQT_NO_IMPORT_QT47_QML -DQ_OS_BLACKBERRY -DQT_SHARED -DQT_CORE_LIB -DQT_GUI_LIB -DQT_DECLARATIVE_LIB -DBBPORT_HAVE_NATIVE_TLS -Wno-deprecated -w'.split()
flags+=['-I'+x for x in ['build','src','src/matrix','BBportHeadless/src','third_party/olm/include','third_party/opus/include','third_party/mbedtls/include',I+'/bb1']+[I+'/qt4/'+x for x in ['','QtCore','QtGui','QtNetwork','QtDeclarative','QtXml']]]
for x in [I+'/cpp/c',I+'/cpp',I,sp.check_output([A+'g++','-print-file-name=include'],text=True).strip()]:flags+=['-isystem',x]
src=list(P('src').rglob('*.cpp'))+list(P('BBportHeadless/src').glob('*.cpp'))
headers=[p.with_suffix('.hpp') for p in src if p.with_suffix('.hpp').exists()]
for h in headers:
 if 'Q_OBJECT' in h.read_text("utf8"):
  m=B/('moc_'+h.stem+'.cpp')
  if not m.exists() or P(__file__).stat().st_mtime>m.stat().st_mtime or not m.stat().st_size or h.stat().st_mtime>m.stat().st_mtime:sp.check_call([H+'/usr/bin/moc.exe','-DBBPORT_HAVE_NATIVE_TLS',h,'-o',m])
  src.append(m)
def compile(p):
 o=B/(p.stem+'.o')
 if not o.exists() or max(x.stat().st_mtime for x in [p,*headers,inc,P('src/tripshare.hpp'),P('src/matrix/tapes.hpp'),P('src/matrix/cachepolicy.hpp'),P('src/matrix/reelmp4.hpp'),P('src/matrix/newbeephub.hpp'),P('src/matrix/synclease.hpp'),P('src/matrix/muterules.hpp'),P('src/matrix/sessioncache.hpp'),P('src/matrix/roompolicy.hpp'),P(__file__)])>o.stat().st_mtime:
  print(p,flush=True)
  return sp.call([A+'g++',*flags,'-c',p,'-o',o])
with cf.ThreadPoolExecutor(5) as pool:
 if any(list(pool.map(compile,src))):raise SystemExit(1)
for head in [False,True]:
 out=P('BBportHeadless/arm/BBportHeadless' if head else 'arm/o.le-v7/BBport.so')
 out.parent.mkdir(exist_ok=True,parents=True)
 objects=[B/(p.stem+'.o') for p in src if (p.stem.replace('moc_','') in 'applicationheadless headless_main matrixapi keybackupmanager olmcryptomanager syncengine notificationmanager base58 tlsnetworkreply tlsnetworkaccessmanager'.split() if head else 'headless' not in p.stem)]
 libs=['third_party/'+x+'/lib/armv7/lib'+y+'.a' for x,y in [('olm','olm'),('mbedtls','mbedtls_all'),('opus','opus')]]
 paths=[]
 for x in [L,U,U+'/qt4/lib',U+'/bb1',L+'/gcc/4.8.3',G]:paths+=['-L',x,'-rpath-link',x]
 sp.check_call([A+'ld',*paths,*'-m armelf -EL -z now --hash-style=both --build-id=md5 --eh-frame-hdr -o'.split(),out,*(['-pie','--dynamic-linker','/usr/lib/ldqnx.so.2',L+'/crt1S.o'] if head else ['-shared','-Bsymbolic','-z','text','-soname','BBport.so','-z','defs']),L+'/crti.o',G+'/crtbegin.o',*objects,*libs,'--as-needed',*'-lunifieddatasourcec -lbbplatform -lbbdata -lbbsystem -lbb -lbbcascades -lQtDeclarative -lQtGui -lQtNetwork -lQtCore -lbps -lmmrndclient -lstrm -lsocket -lm -lcxa -l:libcpp.so.4'.split(),G+'/libgcc.a','-lc','-Bstatic','-lcS',G+'/libgcc.a',G+'/crtend.o',L+'/crtn.o'])


sp.check_call([H+'/usr/bin/blackberry-nativepackager.bat','-package','-configuration','Device-Release',f'../NewBeep-{version}-armv7.bar','bar-descriptor.xml'])
