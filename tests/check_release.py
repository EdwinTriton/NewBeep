from pathlib import Path
from zipfile import ZipFile
from hashlib import sha256
import re, subprocess as sp
root = Path(__file__).resolve().parents[1]
src = (root / "src/matrix/olmcryptomanager.cpp").read_text("utf8")
# Exercise the exact decimal conversion compiled into the phone client.
start = src.index("int n1 =")
end = src.index("setVerificationSas(", start)
test = r"""
#include <cassert>
#include <cstdio>
int main() {
    unsigned long long state = 0;
    for (int i = 0; i < 65536; ++i) {
        unsigned char b[5];
        state = (state * 6364136223846793005ULL + 1) & ((1ULL << 40) - 1);
        for (int j = 0; j < 5; ++j) b[j] = state >> (32 - 8*j);
""" + src[start:end] + r"""
        assert(n1 == 1000 + ((state >> 27) & 8191));
        assert(n2 == 1000 + ((state >> 14) & 8191));
        assert(n3 == 1000 + ((state >> 1) & 8191));
    }
    puts("PASS: 65536 decimal SAS vectors");
}
"""
testfile = root / 'build' / 'sas_test.cpp'
testfile.write_text(test, 'utf8')
exe = testfile.with_suffix('.exe')
sp.check_call(['g++', testfile, '-o', exe])
sp.check_call([exe])
bar = root.parent / "NewBeep-1.1.0.26-armv7.bar"
with ZipFile(bar) as z:
    assert z.testzip() is None
    manifest = z.read('META-INF/MANIFEST.MF').decode()
    for field in ('Package-Name: it.bbport.client','Package-Version: 1.1.0.26',
                  'Package-Architecture: armle-v7','Entry-Point-Type: Qnx/Cascades',
                  'Entry-Point-Type: Qnx/Elf','access_led_control',
                  'Application-Name: NewBeep','Entry-Point-Name: NewBeep Background Sync',
                  'CASCADES_THEME=dark'):
        assert field in manifest, field
    assert "Entry-Point-Splash-Screen" not in manifest and "native/launch.png" not in z.namelist()
    assert z.read("native/assets/instagram.py")==(root/"assets/instagram.py").read_bytes()
    for feature in ["_sys_headless_nostop","_sys_headless_xlarge","_sys_access_pim_unified","run_when_backgrounded"]:
        assert feature in manifest
    for name in ("hub-account.png","hub-unread.png"):
        assert z.read("public/"+name)==(root/"design"/name).read_bytes()
    for name in ("BBport.so","BBportHeadless"):
        binary=z.read("native/"+name)
        assert b"uds_register_client" in binary and b"uds_item_added" in binary and b"matrix-sync.lock" in binary
    assert b'firstLayout()' in z.read('native/assets/Launch.qml')
    assert b'PingLoader' in z.read('native/assets/Launch.qml')
    assert b'prepareLaunch()' in z.read('native/BBport.so')
    main = z.read('native/assets/main.qml')
    assert b'beepStyle.palette.buildVersion' in main and b'1.1.0.26' in z.read('native/BBport.so')
    loader = z.read('native/assets/PingLoader.qml')
    assert b'beepStyle.palette.loadingLine' in loader and main.count(b'PingLoader {')==2
    assert b'Who needs a smartphone anyway?' in z.read('native/BBport.so')
    assert b'AnimationRepeatCount.Forever'  in loader and b'laidOut && active' in loader
    assert b'onTouchCapture:' in main and b'adjacentChat(' in main and b'keyListeners:' in main
    assert b'TapeDeck {' in main and b'cycleLimit()' in main
    for cue in ('Attention','Supernatural','HypeBoy','BubbleGum','SuperShy','Click'):
        name = 'NewBeep-' + cue + '.wav'
        data = z.read('native/assets/' + name)
        assert data == (root / 'assets' / name).read_bytes() and data.startswith(b'RIFF')
    for target in ('BBport.so', 'BBportHeadless'):
        assert b'originalTone' in z.read('native/' + target)

    assert b'nova-candy.png' in main and b'roomRow.ListItem.view.rowWidth' in main
    assert b'Supernatural' in z.read('native/BBport.so')
    assert b'Hype Boy' in z.read('native/BBport.so')
    assert b'Mute on Q10' in main and b'sky-wordmark.png' in main
    for target in ('BBport.so', 'BBportHeadless'):
        for marker in (b'm.push_rules', b'_muted_v1', b'toggleLocalMute'):
            assert marker in z.read('native/' + target), marker
    cover = z.read('native/assets/cover.qml')
    for prefix in ('', 'gum-', 'shy-', 'nova-', 'sky-'):
        assert ('asset:///' + prefix + 'oval.png').encode() in cover
        for name, dims in [('oval', (1024, 600)), ('stage', (288, 288)), ('ears', (288, 288))]:
            asset = prefix + name + '.png'
            data = z.read('native/assets/' + asset)
            assert data == (root / 'assets' / asset).read_bytes()
            assert tuple(int.from_bytes(data[i:i+4], 'big') for i in (16, 20)) == dims, asset
    for path in (root / 'assets').glob('*.qml'):
        for asset in re.findall(r'asset:///([\w-]+\.png)', path.read_text('utf8')):
            assert 'native/assets/' + asset in z.namelist(), asset
    assert b'unreadOnly' not in main and b'attachmentBusy' in main
    assert b'unreadOnly' not in main and b'LayoutOrientation.BottomToTop' in main and b'scrollToPosition(ScrollPosition.End' not in main
    assert b'refreshChats()' in main
    ui = z.read('native/BBport.so')
    assert b'nextLogoColor()' in ui and b'logoColorChanged()' in ui
    assert 'application/vnd.newlines.trip' in manifest and b'retryOpenRoom()' in ui
    assert b'application/vnd.newlines.eta' in ui and 'application/vnd.newlines.eta' in manifest
    assert b'beepStyle.takeEta()' in main and b'roomRow.hiddenChat' in main and b'toggleShy' in ui
    inbox = main.split(b'id: roomRow',1)[1].split(b'ListItemData.timeLabel',1)[0]
    for field in (b'value: roomRow.visibleName', b'value: roomRow.hiddenChat ? "Preview hidden"'):
        cell = inbox.split(field,1)[0].rsplit(b'Container {',1)[1]
        assert b'spaceQuota: 1' in cell.split(b'ProfileName {')[0]
        assert b'spaceQuota' not in cell.split(b'ProfileName {')[1]
    assert b'superShy'  in z.read("native/BBportHeadless")
    assert b'ListItemData.actions.led()' not in main
    assert b'chooseRoomLed(ListItemData.roomId)' in main.split(b'Mute on Q10')[1].split(b'preferredWidth:')[0]
    assert b'chooseRoomLed' in ui and b'Choose sender' in ui
    for action in ['reply', 'edit', 'copy', 'remove']:
        assert ('ListItemData.actions.' + action + '()').encode() in main
    assert b'reactBunny' not in main and all(x in main and x in ui for x in [b'bubbleTap',b'defaultReaction',b'reactTo'])
    assert b'actions.like()' not in main and b'defaultImageSource: "asset:///emoji/1f430.png"' in main
    assert chr(0x1f430).encode('utf-8') in ui
    assert z.read('native/assets/emoji/1f430.png').startswith(b'\x89PNG')
    for feature in (b'org.matrix.msc3245.voice', b'org.matrix.msc1767.audio', b'com.beeper.room_features',
                    b'receiptAccepted(QString,QString)', b'observeRoom(QString,QVariantMap)', b'acknowledgeRead(QString,QString)'):
        assert feature in ui, feature
    assert b'org.matrix.msc3245.voice_message' not in ui
    for asset in ('BeepEmoji.ttf','emojimap.js','EmojiDeck.qml','EmojiTile.qml'):
        assert z.read('native/assets/'+asset)==(root/'assets'/asset).read_bytes()
    assert b'messageView.readText(item.body)' not in main and b'Read full text' in main
    assert b'insertPlainText(key)' in main and b'emojiStyle.style' in main
    assert b'bridgeStatus'  in z.read('native/assets/MessageBubbleContent.qml')
    assert b'com.beeper.message_send_status' in z.read('native/BBport.so')
    for asset in ('cassette.png','stage.png','lemon.png','gum.png','icon.png','Ping.png','ears.png','wordmark.png','NewBeep.wav','back.png','plus.png','send.png','menu.png','close.png','stop.png','mic.png'):
        assert z.read('native/assets/' + asset) == (root / 'assets' / asset).read_bytes()
    for path in (root / 'assets').glob('*.qml'):
        qml = path.name
        assert z.read('native/assets/' + qml) == path.read_bytes()
        sp.check_call(['qmlformat', path], stdout=sp.DEVNULL)
    for path in [root / 'arm/o.le-v7/BBport.so', root / 'BBportHeadless/arm/BBportHeadless']:
        binary = z.read('native/' + path.name)
        assert binary == path.read_bytes()
        assert binary[:4] == b'\x7fELF' and binary[18:20] == b'\x28\x00'
        for secret in [b'bbport_ssss_log', b'bbport_megolm_secret', b'ssssRawKey=', b'bbport_olm_log']:
            assert secret not in binary
        details = sp.check_output(['arm-none-eabi-readelf', '-ldWs', path], text=True)
        assert 'TEXTREL' not in details and 'led_request_color' in details
        if path.suffix == '.so':
            assert 'INTERP ' not in details and '[BBport.so]' in details and re.search(r'GLOBAL +DEFAULT +\d+ main$', details, re.M)
        else:
            assert '/usr/lib/ldqnx.so.2' in details
    print('PASS: archive integrity, manifest, QML syntax, release binaries, log removal')
    print(sha256(bar.read_bytes()).hexdigest())
