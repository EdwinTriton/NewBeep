<p align="center"><img src="assets/icon.png" width="112" alt="NewBeep"></p>

# NewBeep

I wanted to answer Instagram DMs on my BlackBerry Q10. Mostly I wanted to put my thumbs back on that keyboard.

NewBeep is a native BlackBerry 10 chat client built on [BBport](https://github.com/damianolampisti00/bbport). It speaks Matrix. I use Beeper to bring my Instagram conversations into Matrix, so I can leave the browser closed and reply from the Q10. You can also use a regular Matrix account.

**[Download the latest BAR](https://github.com/EdwinTriton/NewBeep/releases/latest) · [Set up your phone](#setting-up-a-q10)**

## A few things worth trying

- Press **B** to jump to the newest message or **T** to go back to the top of the loaded history. Move the cursor out of the text box first.
- Swipe left on a message to reply. Tap the quoted part of a reply to jump back to the original when it's available.
- Double-tap to react. The default is a rabbit. Change it in Settings or hold a message to pick a different emoji. Hold for **Read full text** too.
- Tap the bunny beside the composer for the emoji picker. The first strip holds your recent picks. Names and previews use bundled artwork for emoji the phone can't draw.
- Hold a conversation in the inbox for **Mute on Q10** or **Sender LED color**. I like being able to tell who wrote without picking up the phone.

There are five cassettes in Settings. Attention, Supernatural, Hype Boy, Bubble Gum and Super Shy each change the colors and artwork. The original chirp is still there.

## Before relying on it

NewBeep can send text, pictures and voice notes. What arrives on the other end depends on the bridge. A message reaching Matrix is only the first step. If in doubt, check the conversation in the original app. Background alerts can arrive late on BB10.

Keep another trusted client signed in. A verified device can still be missing the keys for an older conversation. BB10 is a discontinued platform, and this build hasn't had an independent security audit.

## Building from source

The release targets ARMv7. The names BBport and BBportHeadless in the project are intentional. The first is the Cascades interface and the second handles background work.

On Windows, install Python 3.9 or newer, Java for the BlackBerry packager, the BB10 Native SDK and devkitARM. Check the three paths at the top of [build_q10.py](build_q10.py). This build uses SDK host 10.3.1.12 and target 10.3.1.995. From the project root run

```powershell
py -X utf8 build_q10.py
```

The script generates the theme table, builds both binaries and writes an unsigned BAR one directory above the checkout. Run `node tests/emoji.js` to check the picker and preview rendering. The full package checks in `tests/check_release.py` also need a host g++, qmlformat and arm-none-eabi-readelf on PATH.

## Credits

Thanks to [damianolampisti00](https://github.com/damianolampisti00/bbport) for making BBport. NewBeep is based on [13f8b3e](https://github.com/damianolampisti00/bbport/commit/13f8b3e2d48a25a32a8a698984610e01a8ef0e67) and carries forward its [GPLv3 license](LICENSE).

The app uses [libolm](https://gitlab.matrix.org/matrix-org/olm), [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) and [Opus](https://opus-codec.org/). Emoji artwork comes from [Twemoji](https://github.com/jdecked/twemoji) by Twitter and contributors, adapted for BB10 under [CC BY 4.0](assets/emoji/LICENSE.txt).

## Setting up a Q10

1. **Start with Beeper.** On your other phone or computer, connect Instagram in Beeper and send a test message. Make sure the conversation appears there. NewBeep signs in to Matrix, so you won't enter your Instagram password on the BlackBerry.
2. **Keep a trusted session open.** I used Element with the same Matrix account for verification. Check that you can read the chat there and have your recovery key saved somewhere safe before changing anything on the Q10.
3. **Install the BAR.** The release is unsigned. You need a BB10 phone already able to install unsigned BARs. Download the armv7 BAR from Releases, connect over USB and install it with your usual BB10 sideloader. NewBeep uses the same package ID as BBport (`it.bbport.client`). Treat it as an update. If asked to remove the old app, stop and check your key backup first.
4. **Sign in.** For Beeper, leave the server at `https://matrix.beeper.com`. Choose **Existing access token** if you have a Matrix session token for this device. Enter your full Matrix ID (`@name:server`) and that session's token. Use password login only if your homeserver supports it. A Beeper desktop API token and a Matrix access token are different. Never post a token or recovery key in an issue.
5. **Verify the phone.** Open **Settings → Verification and keys → Verify device**. Accept the request on your trusted client and compare the codes on both screens. Confirm only if they match. Use **Recovery key** at sign-in or **Unlock** in Settings to restore backed-up message keys.
6. **Try a new message both ways.** If a whole chat still appears encrypted, open it in Beeper and check it in Element. Leave both clients online while NewBeep syncs. If Element also can't decrypt an attachment, reinstalling NewBeep won't recover the missing key.

### Optional media tools

Text chat works without [BerryCore](https://github.com/sw7ft/BerryCore). For video conversion and Instagram post handling, install BerryCore with ffmpeg and Python 3 under `/accounts/1000/shared/misc/berrycore`. For the Instagram helper, run this in a shell on the phone so the app can find the package outside the shell's private storage.

```sh
/accounts/1000/shared/misc/berrycore/bin/python3 -m pip install --target=/accounts/1000/shared/misc/berrycore/pylib parth-dl
```

Reopen NewBeep and try a short public clip first. Private, expired or restricted posts may only show a thumbnail.
