/*
 * Copyright (c) 2011-2015 BlackBerry Limited.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

import bb.cascades 1.4
import "emojimap.js" as Art
import bb.cascades.pickers 1.0
import bb.multimedia 1.0
import it.bbport 1.0

// Real Matrix-backed client: login, live room list (/sync), conversation
// with text + photo messages, typing indicators and read receipts.
//
// Login <-> chat list is a plain visibility toggle bound to
// matrixApi.loggedIn (a Q_PROPERTY with NOTIFY), not an imperative push/pop,
// so it needs no signal-handler wiring onto an external C++ object.
NavigationPane {
    id: navigationPane
    function showEmoji(mode,source,eventId) {
        if (shield || !source || navigationPane.top !== source) return
        messageListModel.cancelBubbleTap()
        var page = emojiPage.createObject()
        if (!page) return
        page.recent = messageListModel.recentEmoji()
        page.mode = mode
        page.origin = source
        page.room = messageListModel.roomId
        page.target = eventId
        navigationPane.push(page)
    }
    backButtonsVisible: false
    property bool shield: notifications.shy
    onShieldChanged: {
        if (shield && searchField) searchField.text = "";
        if (!shield && navigationPane.ready) openPending();
    }
    property string nextChatId: ""
    property string nextChatName: ""
    function adjacentChat(step) {
        if (nextChatId.length || navigationPane.count() !== 2) return;
        var index = roomListModel.indexOfRoom(messageListModel.roomId);
        if (index < 0) return;
        for (index += step; index >= 0 && index < roomListModel.visibleCount; index += step) {
            var room = roomListModel.roomAt(index);
            if (!room.roomId || room.isInvite) continue;
            nextChatId = room.roomId;
            nextChatName = room.name || "Conversation";
            if (!navigationPane.pop()) nextChatId = "";
            return;
        }
    }
    keyListeners: [
        KeyListener {
            onKeyPressed: {
                if (!matrixApi.loggedIn || event.ctrlPressed || event.altPressed) return;
                var c = event.unicode;
                if (!c || c.length !== 1) return;
                var k = c.toLowerCase();
                if (event.shiftPressed && k === "y" &&
                        ((navigationPane.top === inboxPage && !searchField.focused) ||
                         (navigationPane.top && navigationPane.top.canHide))) {
                    notifications.toggleShy();
                    return;
                }
                if (navigationPane.shield) return;
                if (navigationPane.top === inboxPage) {
                    if (searchField.focused || !navigationPane.ready) return;
                    if (!event.shiftPressed && (k === "b" || k === "t")) {
                        if (roomListModel.visibleCount)
                            roomView.scrollToItem([k === "b" ? roomListModel.visibleCount - 1 : 0]);
                    } else if (c.charCodeAt(0) > 32 && c.charCodeAt(0) !== 127 && c.charCodeAt(0) < 57344) {
                        var first = (!event.shiftPressed && k === "s") ? "" : c;
                        searchField.requestFocus();
                        searchField.text = first;
                        searchField.editor.cursorPosition = first.length;
                    }
                } else if (navigationPane.top && navigationPane.top.chatKey && !event.shiftPressed) {
                    navigationPane.top.chatKey(k);
                }
            }
        }
    ]
    function closeToInbox() {
        nextChatId = "";
        while (navigationPane.count() > 1) {
            if (!navigationPane.pop()) break;
        }
    }

    onPopTransitionEnded: {
        if (navigationPane.count() === 1) messageListModel.roomId = "";
        if (page && page.cancelVoice) page.cancelVoice();
        if (page && page.stopVideo) page.stopVideo();
        if (page) page.destroy();
        if (navigationPane.top && navigationPane.top.restoreInput) navigationPane.top.restoreInput()
        if (nextChatId.length) {
            var target = nextChatId;
            nextChatId = "";
            if (navigationPane.count() === 1 && matrixApi.loggedIn)
                openConversation(target, nextChatName);
        }
    }

    function openConversation(roomId, name) {
        if (shield || !matrixApi.loggedIn || !roomId) return;
        notifications.setCurrentRoomId(roomId);
        messageListModel.roomId = roomId;
        var page = conversationPage.createObject();
        page.contactName = name || "Conversation";
        page.chatId = roomId;
        navigationPane.push(page);
    }

    // Tapping a notification re-invokes the app with a roomId payload,
    // which ApplicationUI's InvokeManager handler hands to
    // roomListModel.requestOpenRoom() -- see notificationmanager.cpp for
    // where each Notification's InvokeRequest is attached. Pops back to the
    // inbox first rather than pushing on top of whatever's already open, so
    // tapping a notification always lands on exactly that one conversation
    // (not stacked behind/on top of an unrelated page).
    property string pendingRoomWatcher: roomListModel.pendingOpenRoomId
    property bool ready: matrixApi.loggedIn && syncEngine.initialSyncDone
    onPendingRoomWatcherChanged: openPending()
    onReadyChanged: openPending()
    function openPending() {
        if (shield || !ready || !pendingRoomWatcher) return;
        var id = pendingRoomWatcher;
        var name = roomListModel.roomName(id);
        if (!name) return;
        roomListModel.clearPendingRoom();
        closeToInbox();
        openConversation(id, name);
    }

    // Unlocks the Megolm key backup right away on login (if a Recovery Key
    // was entered on the login screen), before the initial /sync even
    // starts -- so historical encrypted messages have a chance to decrypt
    // as they arrive instead of showing the "encrypted" placeholder first
    // and only getting patched in later via a separate manual unlock.
    property bool loggedInWatcher: matrixApi.loggedIn
    onLoggedInWatcherChanged: {
        if (loggedInWatcher && recoveryKeyField.text.length > 0) {
            keyBackupManager.unlock(recoveryKeyField.text);
            recoveryKeyField.text = "";
        }
        if (loggedInWatcher) {
            secretField.text = "";
        } else {
            closeToInbox();
            searchField.text = "";
            recoveryKeyField.text = "";
            secretField.text = "";
        }
    }

    function openImage(localUrl) {
        var page = imageViewerPage.createObject();
        page.imageUrl = localUrl;
        navigationPane.push(page);
    }

    // firstSlideUrl is the one slide already available locally (the exact
    // image/video that was actually shared into the chat) -- shown
    // immediately so the gallery never opens to a blank/loading screen,
    // while MediaManager::fetchInstagramCarousel() (kicked off by the
    // caller, not here) fills in the rest of the carousel in the
    // background. See conversation for why carousel-slide shares need this
    // separate gallery instead of the plain single-image viewer.
    function openInstagramCarousel(instagramUrl, firstSlideType, firstSlideUrl) {
        var page = carouselViewerPage.createObject();
        page.instagramUrl = instagramUrl;
        page.firstSlideType = firstSlideType;
        page.firstSlideUrl = firstSlideUrl;
        navigationPane.push(page);
    }

    function openVideo(localUrl, durationMs, videoWidth, videoHeight) {
        var page = videoViewerPage.createObject();
        page.durationMs = durationMs > 0 ? durationMs : 0;
        page.videoWidth = videoWidth > 0 ? videoWidth : 0;
        page.videoHeight = videoHeight > 0 ? videoHeight : 0;
        navigationPane.push(page);
        page.videoUrl = localUrl;
    }

    attachedObjects: [
        TextStyleDefinition {
            id: emojiStyle
            fontFamily: "sans-serif, BeepEmoji"
            rules: FontFaceRule {
                source: "asset:///BeepEmoji.ttf"
                fontFamily: "BeepEmoji"
            }
        },
        ComponentDefinition {
            id: emojiPage
            EmojiDeck {
                id: chooser
                onDismissed: { if (navigationPane.top === chooser) navigationPane.pop() }
                onChosen: {
                    if (!symbol || navigationPane.top !== chooser || navigationPane.shield) return
                    if (chooser.mode === "default") messageListModel.defaultReaction = symbol
                    else if (chooser.room && chooser.room === messageListModel.roomId && chooser.origin && chooser.origin.chatId === chooser.room) {
                        if (chooser.mode === "react") messageListModel.reactTo(chooser.room, chooser.target, symbol)
                        else chooser.origin.insertEmoji(symbol)
                    }
                    navigationPane.pop()
                }
            }
        },
        ComponentDefinition {
            id: fullTextPage
            Page {
                id: fullTextRoot
                property string bodyText: ""
                titleBar: TitleBar { title: "Message" }
                ScrollView {
                    horizontalAlignment: HorizontalAlignment.Fill
                    Container {
                        leftPadding: ui.du(2)
                        rightPadding: ui.du(2)
                        topPadding: ui.du(2)
                        bottomPadding: ui.du(3)
                        BubbleText {
                            value: fullTextRoot.bodyText
                            budget: ui.du(74)
                            ink: Color.create(beepStyle.palette.text)
                        }
                    }
                }
            }
        },
        ComponentDefinition {
            id: videoViewerPage
            Page {
                property string videoUrl: ""
                property bool playbackFailed: false
                property bool playing: false
                property int durationMs: 0
                property int videoWidth: 0
                property int videoHeight: 0
                // openVideo() sets page.videoUrl AFTER createObject() already
                // returned -- by which point Component.onCreationCompleted has
                // already fired (it runs synchronously during createObject(),
                // before the caller's next line executes), so wiring the
                // player there always saw videoUrl still at its default "".
                // A property-change handler fires at the right time instead:
                // once when videoUrl is actually assigned.
                function tryStartPlayback() {
                    if (videoUrl.length === 0) return;
                    // Talks to mm-renderer directly (NativeVideoPlayer, see
                    // src/matrix/nativevideoplayer.cpp) rather than
                    // bb::multimedia::MediaPlayer, which bound correctly
                    // (boundToWindow/windowAttached/videoDimensions all
                    // fired) but always rendered solid black on-device --
                    // confirmed a Cascades wrapper bug, not a codec/platform
                    // one, via an on-device A/B test against a bare
                    // mm-renderer sample. Still targets this same
                    // ForeignWindowControl via the same
                    // "screen:?wingrp=...&winid=..." URL scheme that sample
                    // used.
                    playing = nativeVideoPlayer.play(videoUrl, "bbportVideoSurface", fwcVideoSurface.windowGroup, fwcVideoSurface.pixelWidth, fwcVideoSurface.pixelHeight);
                    playbackFailed = !playing
                }
                onVideoUrlChanged: tryStartPlayback()
                // Called from navigationPane's onPopTransitionEnded (outer
                // scope, reachable regardless of swipe-back vs a
                // programmatic pop) so mm-renderer always actually stops
                // instead of continuing to play behind the popped page.
                function stopVideo() {
                    nativeVideoPlayer.stop();
                    playing = false;
                }
                Container {
                    layout: DockLayout {}
                    background: Color.Black
                    // Video needs a dedicated Screen Graphics window surface --
                    // it can't render directly into a Cascades ImageView/Label
                    // like a static image can. ForeignWindowControl "punches a
                    // hole" in the scene for that surface; mm-renderer (via
                    // NativeVideoPlayer) creates a Screen child window that
                    // joins this control's windowId/windowGroup.
                    ForeignWindowControl {
                        id: fwcVideoSurface
                        // Sized to letterbox: mm-renderer scales the video
                        // to fill whatever rectangle this control occupies,
                        // cropping instead of adding bars if the aspect
                        // ratio doesn't match -- a fixed 720x720 square made
                        // every non-square video look "zoomed in" (cropped).
                        // Fitting the control itself to the video's own
                        // aspect ratio (known from the message's
                        // content.info.w/h, same field the reply/thumbnail
                        // logic already uses) within a 720x720 box gives
                        // real letterboxing: the surrounding black
                        // background (this Container) shows as the bars.
                        property int maxBox: 720
                        // Raw physical-pixel values, kept separate from
                        // preferredWidth/Height below: Cascades layout
                        // properties are DU by default, and a bare number
                        // (no ui.px() wrapping) is interpreted as DU, not
                        // pixels -- confirmed against BlackBerry's own
                        // helloforeignwindow sample, which always wraps a
                        // ForeignWindowControl's size in ui.px() for exactly
                        // this reason. tryStartPlayback() passes these two
                        // (not preferredWidth/Height, which after ui.px()
                        // wrapping below no longer hold a pixel count) to
                        // NativeVideoPlayer.play() as its destWidth/
                        // destHeight, which mm-renderer needs in real pixels
                        // to know its own destination rectangle.
                        // A single ternary expression, not a `{...}` block:
                        // confirmed on-device (a real "Property value set
                        // multiple times" fatal QML load error, breaking the
                        // whole app) that neither `property int x: {...}`
                        // nor "declare with a default, then rebind
                        // separately" is valid here -- a custom property
                        // declaration's initializer must be one expression,
                        // and can only ever be assigned once in the same
                        // object.
                        property int pixelWidth: (videoWidth <= 0 || videoHeight <= 0) ? maxBox
                                : Math.round(videoWidth * Math.min(maxBox / videoWidth, maxBox / videoHeight))
                        property int pixelHeight: (videoWidth <= 0 || videoHeight <= 0) ? maxBox
                                : Math.round(videoHeight * Math.min(maxBox / videoWidth, maxBox / videoHeight))
                        preferredWidth: ui.px(pixelWidth)
                        preferredHeight: ui.px(pixelHeight)
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                        windowId: "bbportVideoSurface"
                        // No WindowProperty.SourceSize here -- that forces
                        // the window's "sampled region" to match this
                        // control's own size instead of the video's native
                        // resolution, which is why an earlier attempt
                        // showed the video at native size pinned to the
                        // top-left instead of scaled to fill.
                        updatedProperties: WindowProperty.Position | WindowProperty.Size
                        visible: boundToWindow
                    }
                    Container {
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Bottom
                        bottomMargin: ui.du(3)
                        layout: StackLayout {}
                        Container {
                            // Scrub bar: NativeVideoPlayer doesn't report
                            // live position (that needs mm-renderer's PPS
                            // event stream, deliberately not wired up here
                            // to avoid re-opening the Cascades/BPS event-loop
                            // conflict this whole player exists to sidestep)
                            // -- position is approximated locally by a timer
                            // while playing, reset on seek. Duration comes
                            // from the message's own content.info.duration
                            // (already known before playback even starts),
                            // same field the audio player uses.
                            visible: durationMs > 0
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            leftMargin: ui.du(2); rightMargin: ui.du(2); bottomMargin: ui.du(1)
                            Slider {
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                fromValue: 0
                                toValue: durationMs > 0 ? durationMs : 1
                                value: nativeVideoPlayer.positionMs
                                onValueChanged: {
                                    if (Math.abs(value - nativeVideoPlayer.positionMs) > 800) {
                                        nativeVideoPlayer.seek(value);
                                    }
                                }
                            }
                            Label {
                                text: {
                                    var posSec = Math.floor(nativeVideoPlayer.positionMs / 1000);
                                    var durSec = Math.floor(durationMs / 1000);
                                    var posMm = Math.floor(posSec / 60);
                                    var posSs = posSec % 60;
                                    var durMm = Math.floor(durSec / 60);
                                    var durSs = durSec % 60;
                                    var posStr = posMm + ":" + (posSs < 10 ? "0" : "") + posSs;
                                    var durStr = durMm + ":" + (durSs < 10 ? "0" : "") + durSs;
                                    return posStr + " / " + durStr;
                                }
                                verticalAlignment: VerticalAlignment.Center
                                leftMargin: ui.du(1)
                                textStyle.base: SystemDefaults.TextStyles.SmallText
                                textStyle.color: Color.White
                            }
                        }
                        Button {
                            text: playbackFailed ? "Open in Videos" : (playing ? "Pause" : "Play")
                            appearance: ControlAppearance.Plain
                            color: Color.create(beepStyle.palette.button)
                            preferredWidth: ui.du(24)
                            onClicked: {
                                if (playbackFailed) { mediaManager.openVideoExternally(videoUrl); return }
                                if (playing) {
                                    nativeVideoPlayer.pause();
                                    playing = false;
                                } else {
                                    nativeVideoPlayer.resume();
                                    playing = true;
                                }
                            }
                        }
                    }
                    attachedObjects: [
                        NativeVideoPlayer {
                            id: nativeVideoPlayer
                        }
                    ]
                }
            }
        },
        ComponentDefinition {
            id: settingsPage
            Page {
                id: settingsRoot
                property bool confirmExit: false
                property bool optedRenew: false
                titleBar: TitleBar {
                    kind: TitleBarKind.FreeForm
                    kindProperties: FreeFormTitleBarKindProperties {
                        Container {
                            background: Color.create(beepStyle.palette.panel)
                            horizontalAlignment: HorizontalAlignment.Fill
                            preferredHeight: ui.du(8)
                            leftPadding: ui.du(1)
                            rightPadding: ui.du(1)
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            ImageButton {
                                defaultImageSource: (beepStyle.logoColor === 4 ? "asset:///sky-back.png" : beepStyle.logoColor === 3 ? "asset:///nova-back.png" : (beepStyle.logoColor === 1 ? "asset:///gum-back.png" : (beepStyle.logoColor === 2 ? "asset:///shy-back.png" : "asset:///back.png")))
                                preferredWidth: ui.du(7)
                                preferredHeight: ui.du(7)
                                verticalAlignment: VerticalAlignment.Center
                                onClicked: navigationPane.pop()
                            }
                            Label {
                                text: "Settings"
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                verticalAlignment: VerticalAlignment.Center
                                textStyle.fontWeight: FontWeight.Bold
                                textStyle.color: Color.White
                            }
                        }
                    }
                }
                Container {
                    layout: DockLayout {}
                    background: Color.create(beepStyle.palette.base)
                    ScrollView {
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Fill
                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            leftPadding: ui.du(2)
                            rightPadding: ui.du(2)
                            topPadding: ui.du(1.5)
                            bottomPadding: ui.du(3)
                            Label { text: matrixApi.userId; textStyle.color: Color.White; textStyle.fontWeight: FontWeight.Bold }
                            Label { text: "Verification and keys"; textStyle.color: Color.create(beepStyle.palette.accent); topMargin: ui.du(2) }
                        Label {
                            text: olmCryptoManager.verificationStatus || "Verify with Element to share encryption keys."
                            multiline: true
                            textStyle.base: SystemDefaults.TextStyles.SmallText
                            textStyle.color: Color.create(beepStyle.palette.secondary)
                            bottomMargin: ui.du(1)
                        }
                        Container {
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            Button {
                                text: "Verify device"
                                appearance: ControlAppearance.Plain
                                color: Color.create(beepStyle.palette.button)
                                enabled: !olmCryptoManager.verificationActive
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                onClicked: olmCryptoManager.startVerification()
                            }
                            Button {
                                text: "Done"
                                appearance: ControlAppearance.Plain
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                onClicked: navigationPane.pop()
                            }
                        }
                        Label {
                            text: keyBackupManager.busy ? "Checking backup..." :
                                  keyBackupManager.unlocked ? "Key backup unlocked" :
                                  keyBackupManager.lastError || "Unlock backup to retry encrypted messages."
                            multiline: true
                            textStyle.base: SystemDefaults.TextStyles.SmallText
                            textStyle.color: Color.create(beepStyle.palette.secondary)
                        }
                        Container {
                            visible: !keyBackupManager.unlocked && !keyBackupManager.busy
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            TextField {
                                id: retryKey
                                hintText: "Recovery key"
                                inputMode: TextFieldInputMode.Password
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                            Button {
                                text: "Unlock"
                                preferredWidth: ui.du(15)
                                enabled: retryKey.text.length > 0
                                onClicked: {
                                    keyBackupManager.unlock(retryKey.text);
                                    retryKey.text = "";
                                }
                            }
                        }

                            Label { text: "App theme"; textStyle.color: Color.create(beepStyle.palette.brand); topMargin: ui.du(2) }
                            TapeDeck { horizontalAlignment: HorizontalAlignment.Fill }
                            CheckBox {
                                text: "Use original chirp on every tape"
                                checked: beepStyle.originalTone
                                onCheckedChanged: beepStyle.setOriginalTone(checked)
                            }
                            Label { text: "Double-tap reaction"; textStyle.color: Color.create(beepStyle.palette.accent); topMargin: ui.du(2) }
                            Container {
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                EmojiIcon { emoji: messageListModel.defaultReaction; iconSize: ui.du(5); verticalAlignment: VerticalAlignment.Center; rightMargin: ui.du(2) }
                                Button { text: "Change emoji"; onClicked: navigationPane.showEmoji("default",settingsRoot,"") }
                            }
                            Label { text: "Notifications"; textStyle.color: Color.create(beepStyle.palette.accent); topMargin: ui.du(2) }
                            CheckBox {
                                text: "Use custom notification sound"
                                checked: notifications.preference("chirp")
                                onCheckedChanged: notifications.setPreference("chirp", checked)
                            }
                            Button {
                                text: navigationPane.shield ? "Super Shy   /   On" : "Super Shy   /   Off"
                                horizontalAlignment: HorizontalAlignment.Fill
                                onClicked: notifications.toggleShy()
                            }
                            Label {
                                text: "Shift + Y outside text fields hides chats and masks new Hub alerts. Existing Hub entries stay visible."
                                multiline: true
                                textStyle.base: SystemDefaults.TextStyles.SmallText
                                textStyle.color: Color.create(beepStyle.palette.secondary)
                            }
                            CheckBox {
                                enabled: !navigationPane.shield
                                text: "Show message text in the Hub"
                                checked: notifications.preference("preview")
                                onCheckedChanged: notifications.setPreference("preview", checked)
                            }
                            Label {
                                text: "For a custom LED color, hold a chat in the inbox and choose Sender LED color."
                                multiline: true
                                textStyle.base: SystemDefaults.TextStyles.SmallText
                                textStyle.color: Color.create(beepStyle.palette.muted)
                            }
                            Label { text: "Power and media"; textStyle.color: Color.create(beepStyle.palette.accent); topMargin: ui.du(2) }
                            CheckBox {
                                text: "Battery Saver"
                                checked: beepStyle.saver
                                onCheckedChanged: beepStyle.setSaver(checked)
                            }
                            Label {
                                text: "Saver pauses animations and automatic downloads. When closed, it switches live sync to 15-minute checks. Otherwise NewBeep requests live sync with a six-minute recovery timer."
                                multiline: true
                                textStyle.base: SystemDefaults.TextStyles.SmallText
                                textStyle.color: Color.create(beepStyle.palette.muted)
                            }
                            Label {
                                text: notifications.hubActive ? "NewBeep Hub connected" : "Standard BlackBerry notifications"
                                multiline: true
                                textStyle.base: SystemDefaults.TextStyles.SmallText
                                textStyle.color: Color.create(beepStyle.palette.muted)
                            }
                            Label {
                                visible: beepStyle.timerFailed
                                text: "BlackBerry could not update the background timer. Reopen NewBeep to retry."
                                multiline: true
                                textStyle.base: SystemDefaults.TextStyles.SmallText
                                textStyle.color: Color.create("#FFACAC")
                            }
                            CheckBox {
                                text: "Animate Ping and tapes"
                                enabled: !beepStyle.saver
                                checked: beepStyle.motion
                                onCheckedChanged: { if (!beepStyle.saver && checked !== beepStyle.motion) beepStyle.setMotion(checked); }
                            }
                            CheckBox {
                                text: "Auto-download on Wi-Fi only"
                                checked: mediaManager.wifiOnly
                                onCheckedChanged: mediaManager.setWifiOnly(checked)
                            }
                            Label {
                                text: "Tap a message to download it manually, including over mobile data."
                                multiline: true
                                textStyle.base: SystemDefaults.TextStyles.SmallText
                                textStyle.color: Color.create(beepStyle.palette.muted)
                            }
                            Label {
                                text: "Cached downloads   " + mediaManager.cacheSize()
                                textStyle.color: Color.create(beepStyle.palette.brand)
                            }
                            Button {
                                horizontalAlignment: HorizontalAlignment.Fill
                                text: "Cache limit   " + mediaManager.limitMB + " MB   /   Change"
                                onClicked: mediaManager.cycleLimit()
                            }
                            Button {
                                horizontalAlignment: HorizontalAlignment.Fill
                                text: mediaManager.clearPending ? "Cancel scheduled cleanup" : "Clear downloads on next launch"
                                onClicked: mediaManager.toggleClear()
                            }
                            Label {
                                text: "At launch, downloads older than 30 days go first, then the oldest until under the limit. Recordings and chat keys stay untouched."
                                multiline: true
                                textStyle.base: SystemDefaults.TextStyles.SmallText
                                textStyle.color: Color.create(beepStyle.palette.muted)
                            }
                            Label { text: "Keyboard"; textStyle.color: Color.create(beepStyle.palette.accent); topMargin: ui.du(2) }
                            Label {
                                text: "Shift + Y toggles Super Shy outside text fields.\nInbox: type to search, S to focus. Shift + B, T or S starts a search with that letter.\nLists: T top, B bottom. Space pages down, Shift + Space pages up.\nChat: N next, P previous, R reply to newest. Swipe left on a message to reply.\nTyping: Enter sends, Shift + Enter starts a line."
                                multiline: true
                                textStyle.base: SystemDefaults.TextStyles.SmallText
                                textStyle.color: Color.create(beepStyle.palette.secondary)
                            }
                            Button {
                                visible: messageListModel.roomId.length > 0
                                enabled: !optedRenew && !messageListModel.sending && !messageListModel.attachmentBusy
                                text: optedRenew ? "New session on next send" : "Renew chat encryption"
                                horizontalAlignment: HorizontalAlignment.Fill
                                onClicked: {
                                    olmCryptoManager.invalidateRoom(messageListModel.roomId);
                                    optedRenew = true;
                                }
                            }
                            Button {
                                text: syncEngine.initialSyncDone ? "Refresh chat list" : "Refreshing chats..."
                                enabled: syncEngine.initialSyncDone
                                horizontalAlignment: HorizontalAlignment.Fill
                                onClicked: {
                                    searchField.text = "";
                                    roomListModel.searchQuery = "";
                                    syncEngine.refreshChats();
                                }
                            }
                            Button {
                                enabled: !navigationPane.shield
                                text: "Manage hidden chats"
                                horizontalAlignment: HorizontalAlignment.Fill
                                onClicked: navigationPane.push(manageHiddenChatsPage.createObject())
                            }
                            Button {
                                text: confirmExit ? "Confirm sign out" : "Sign out"
                                horizontalAlignment: HorizontalAlignment.Fill
                                onClicked: {
                                    if (!confirmExit) { confirmExit = true; return; }
                                    syncEngine.stop();
                                    matrixApi.logout();
                                }
                            }
                            Label {
                                text: "NewBeep  " + beepStyle.palette.buildVersion
                                horizontalAlignment: HorizontalAlignment.Center
                                textStyle.base: SystemDefaults.TextStyles.SmallText
                                textStyle.color: Color.create(beepStyle.palette.muted)
                            }
                        }
                    }
                    VerificationOverlay {}
                }
            }
        },
        ComponentDefinition {
            id: manageHiddenChatsPage
            Page {
                titleBar: TitleBar {
                    kind: TitleBarKind.FreeForm
                    kindProperties: FreeFormTitleBarKindProperties {
                        Container {
                            background: Color.create(beepStyle.palette.panel)
                            horizontalAlignment: HorizontalAlignment.Fill
                            preferredHeight: ui.du(8)
                            leftPadding: ui.du(1)
                            rightPadding: ui.du(1)
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            ImageButton {
                                defaultImageSource: (beepStyle.logoColor === 4 ? "asset:///sky-back.png" : beepStyle.logoColor === 3 ? "asset:///nova-back.png" : (beepStyle.logoColor === 1 ? "asset:///gum-back.png" : (beepStyle.logoColor === 2 ? "asset:///shy-back.png" : "asset:///back.png")))
                                preferredWidth: ui.du(7)
                                preferredHeight: ui.du(7)
                                verticalAlignment: VerticalAlignment.Center
                                onClicked: navigationPane.pop()
                            }
                            Label {
                                text: "Hidden chats"
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                verticalAlignment: VerticalAlignment.Center
                                textStyle.fontWeight: FontWeight.Bold
                                textStyle.color: Color.White
                            }
                        }
                    }
                }
                onCreationCompleted: {
                    hiddenChatsDataModel.append(roomListModel.allRoomsForManagement());
                }
                Container {
                    layout: DockLayout {}
                    background: Color.create(beepStyle.palette.base)
                    ListView {
                        id: hiddenChatsListView
                        dataModel: ArrayDataModel { id: hiddenChatsDataModel }
                        // Same row-tap-via-onTriggered pattern used
                        // everywhere else in this app (roomView, messageView)
                        // rather than a nested Button inside the delegate --
                        // interactive elements nested inside a
                        // ListItemComponent have repeatedly proven unreliable
                        // in this Cascades build. A tap toggles hidden state.
                        onTriggered: {
                            var item = dataModel.data(indexPath);
                            if (!item) return;
                            if (item.hidden) {
                                roomListModel.unhideRoom(item.roomId);
                            } else {
                                roomListModel.hideRoom(item.roomId);
                            }
                            item.hidden = !item.hidden;
                            dataModel.replace(indexPath[0], item);
                        }
                        listItemComponents: [
                            ListItemComponent {
                                type: ""
                                Container {
                                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                    leftPadding: ui.du(1.5); rightPadding: ui.du(1.5)
                                    topPadding: ui.du(1); bottomPadding: ui.du(1)
                                    background: Color.create(beepStyle.palette.panel)
                                    ProfileName {
                                        value: ListItemData.name || ""
                                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                        verticalAlignment: VerticalAlignment.Center
                                        budget: ui.du(39)
                                        heavy: false
                                    }
                                    Label {
                                        text: ListItemData.hidden ? "Hidden -- tap to show" : "Visible -- tap to hide"
                                        textStyle.base: SystemDefaults.TextStyles.SmallText
                                        textStyle.color: Color.create(beepStyle.palette.muted)
                                        verticalAlignment: VerticalAlignment.Center
                                    }
                                }
                            }
                        ]
                    }
                }
            }
        },
        ComponentDefinition {
            id: imageViewerPage
            Page {
                property string imageUrl: ""
                Container {
                    layout: DockLayout {}
                    background: Color.Black
                    ScrollView {
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Fill
                        scrollViewProperties {
                            pinchToZoomEnabled: true
                            minContentScale: 1.0
                            maxContentScale: 4.0
                            scrollMode: ScrollMode.Both
                            initialScalingMethod: ScalingMethod.AspectFit
                        }
                        Container {
                            ImageView {
                                imageSource: imageUrl
                            }
                        }
                    }
                }
            }
        },
        ComponentDefinition {
            id: carouselViewerPage
            Page {
                property string instagramUrl: ""
                // The one slide already available locally (see
                // openInstagramCarousel()'s doc comment) -- shown as the
                // gallery's first item immediately, before the background
                // fetch below can possibly resolve.
                property string firstSlideType: "image"
                property string firstSlideUrl: ""
                property bool loadingMore: true
                property bool loadError: false

                // One slide full-screen at a time (index into
                // carouselDataModel), not a scrollable list -- Cascades has
                // no page-snapping scroll container (confirmed: no
                // SwipeHandler/PanHandler exists in this SDK, and
                // ListView/ScrollView have no snap-to-item mode), so a
                // horizontal ListView would leave slides stopped mid-drag
                // instead of landing exactly on one. Advancing currentIndex
                // ourselves off a raw touch gesture (below) gives an exact,
                // predictable "always shows exactly one whole slide" result.
                property int currentIndex: 0
                // Plain properties explicitly assigned by refreshCurrentSlide()
                // below, rather than binding ImageView/the position label
                // directly to carouselDataModel.value(currentIndex)/.size():
                // a QML binding only re-evaluates when a property it reads
                // changes, and ArrayDataModel's own append()/clear() aren't
                // property changes -- so a binding on .value()/.size() would
                // silently keep showing stale content the moment the
                // placeholder slide gets replaced by the real fetched list
                // (currentIndex staying at 0 both times is exactly that
                // case). Same "explicit assignment over relying on Cascades
                // binding reactivity" lesson as every other property-mirror
                // in this file.
                property string currentSlideType: "image"
                property string currentSlideUrl: ""
                // 0 when the current slide's own item carries no width/
                // height (an older cached manifest from before parth-dl
                // started reporting them, or a MISSING_INDEX entry) --
                // fwcCarouselVideoSurface below falls back to a fixed
                // square whenever either is 0, same as before this existed.
                property int currentSlideWidth: 0
                property int currentSlideHeight: 0
                property int slideCount: 0
                property string activeVideoUrl: ""
                property bool videoPlaying: false
                // Touch-down x (Container-local), reset to -1 between
                // gestures; isDown()/isUp()/localX are real Q_PROPERTYs on
                // bb::cascades::TouchEvent (verified against the SDK
                // headers), not a guess -- this is a plain "flick" detector,
                // not a live drag-follow animation, to keep it simple and
                // robust: TouchType.Down records the start x, TouchType.Up
                // compares against it once, no per-frame tracking needed.
                property real swipeStartX: -1

                function refreshCurrentSlide() {
                    slideCount = carouselDataModel.size();
                    activeVideoUrl = "";
                    videoPlaying = false;
                    if (currentIndex < 0 || currentIndex >= slideCount) {
                        currentSlideType = "image";
                        currentSlideUrl = "";
                        return;
                    }
                    var item = carouselDataModel.value(currentIndex);
                    currentSlideType = item ? item.type : "image";
                    currentSlideUrl = item ? item.url : "";
                    currentSlideWidth = (item && item.width) ? item.width : 0;
                    currentSlideHeight = (item && item.height) ? item.height : 0;
                    if (currentSlideType === "video" && !beepStyle.saver) activeVideoUrl = currentSlideUrl;
                }
                onActiveVideoUrlChanged: {
                    if (activeVideoUrl.length === 0) return;
                    // Autoplay on arrival, same NativeVideoPlayer/mm-renderer
                    // approach as videoViewerPage (see its own comment for
                    // why: bb::multimedia::MediaPlayer rendered solid black
                    // on-device despite binding correctly).
                    videoPlaying = carouselVideoPlayer.play(activeVideoUrl, "bbportCarouselVideoSurface", fwcCarouselVideoSurface.windowGroup, fwcCarouselVideoSurface.pixelWidth, fwcCarouselVideoSurface.pixelHeight);
                }
                // Called from navigationPane's onPopTransitionEnded (see its
                // own comment) -- without this mm-renderer keeps playing
                // behind the popped page, same reasoning as videoViewerPage.
                function stopVideo() {
                    carouselVideoPlayer.stop();
                    videoPlaying = false;
                }

                // dx <= 0 advances forward (left-drag reveals the next
                // slide, matching Instagram's own gallery -- this is the
                // content the carousel came from); dx > 0 goes back. Past
                // either end there's nothing left to reveal, so the same
                // gesture instead exits the viewer -- symmetric with the
                // system's own edge-swipe-back, so it feels like "falling
                // off" the gallery in either direction.
                function handleSwipe(dx) {
                    var threshold = ui.du(15);
                    if (dx <= -threshold) {
                        if (currentIndex < slideCount - 1) {
                            currentIndex = currentIndex + 1;
                            refreshCurrentSlide();
                        } else {
                            navigationPane.pop();
                        }
                    } else if (dx >= threshold) {
                        if (currentIndex > 0) {
                            currentIndex = currentIndex - 1;
                            refreshCurrentSlide();
                        } else {
                            navigationPane.pop();
                        }
                    } else if (currentSlideType === "video" && !activeVideoUrl.length) {
                        activeVideoUrl = currentSlideUrl;
                    } else if (activeVideoUrl.length > 0) {
                        // Too short to be a swipe -- a plain tap on a video
                        // slide toggles play/pause instead.
                        if (videoPlaying) {
                            carouselVideoPlayer.pause();
                        } else {
                            carouselVideoPlayer.resume();
                        }
                        videoPlaying = !videoPlaying;
                    }
                }

                // NOT started from onCreationCompleted: openInstagramCarousel()
                // calls createObject() then assigns page.instagramUrl/
                // firstSlideType/firstSlideUrl on the lines AFTER -- but
                // Component.onCreationCompleted fires synchronously *during*
                // createObject(), before any of those assignments happen (the
                // exact same trap videoViewerPage's own onVideoUrlChanged
                // comment already documents for videoUrl). Starting here
                // meant instagramUrl was always still "" the moment this ran,
                // so fetchInstagramCarousel("") hit its own first-line empty
                // check and returned instantly with no fetch, no log, and no
                // way to ever leave the loading state -- exactly the
                // "schermo nero, caricamento a oltranza" symptom, confirmed
                // by there being zero yt-dlp log output at all.
                // firstSlideUrl is the LAST of the three properties the
                // caller assigns, so reacting to its change (not
                // instagramUrl's, set first) guarantees all three are
                // already correct by the time this runs.
                property bool startedLoading: false
                onFirstSlideUrlChanged: {
                    if (startedLoading) return;
                    startedLoading = true;
                    carouselDataModel.append([{"type": firstSlideType, "url": firstSlideUrl}]);
                    refreshCurrentSlide();
                    if (!mediaManager.autoMedia()) {
                        var local = mediaManager.cachedCarousel(instagramUrl);
                        loadingMore = false;
                        if (local && local.length > 0) {
                            carouselDataModel.clear();
                            carouselDataModel.append(local);
                            currentIndex = 0;
                            refreshCurrentSlide();
                            return;
                        }
                        waitForTap = true;
                        return;
                    }
                    loadSlides();
                }
                property bool waitForTap: false
                function loadSlides() {
                    waitForTap = false;
                    loadingMore = true;
                    var cached = mediaManager.fetchInstagramCarousel(instagramUrl);
                    if (cached && cached.length > 0) {
                        loadingMore = false;
                        carouselDataModel.clear();
                        carouselDataModel.append(cached);
                        currentIndex = 0;
                        refreshCurrentSlide();
                    }
                }

                // Same "property mirror" pattern as conversationPage's
                // reelWatcher: a freshly created page picks up whatever
                // result is already sitting on messageListModel from a
                // previous carousel fetch (this or a different post), so
                // the instagramUrl match below (not just loadingMore) is
                // what keeps a stale result from a DIFFERENT post from
                // overwriting this page's slides.
                property variant carouselWatcher: messageListModel.instagramCarouselResult
                onCarouselWatcherChanged: {
                    if (!loadingMore) return;
                    if (carouselWatcher.instagramUrl !== instagramUrl) return;
                    loadingMore = false;
                    if (carouselWatcher.ok && carouselWatcher.items && carouselWatcher.items.length > 0) {
                        carouselDataModel.clear();
                        carouselDataModel.append(carouselWatcher.items);
                        currentIndex = 0;
                        refreshCurrentSlide();
                    } else {
                        loadError = true;
                    }
                }

                Container {
                    layout: DockLayout {}
                    background: Color.Black
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Fill
                    onTouch: {
                        if (event.isDown()) {
                            swipeStartX = event.localX;
                        } else if (event.isUp() && swipeStartX >= 0) {
                            var dx = event.localX - swipeStartX;
                            swipeStartX = -1;
                            handleSwipe(dx);
                        }
                    }

                    ImageView {
                        visible: currentSlideType !== "video"
                        imageSource: currentSlideUrl
                        scalingMethod: ScalingMethod.AspectFit
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                    }

                    // Letterboxed within a maxBox square, same as
                    // videoViewerPage's own fwcVideoSurface -- parth-dl
                    // reports each item's real width/height (see
                    // MediaManager::finishInstagramFetch()'s ".dims"
                    // sidecar handling), so this now sizes against real
                    // content dimensions the same way, falling back to a
                    // plain maxBox square only when they're unknown (0).
                    ForeignWindowControl {
                        id: fwcCarouselVideoSurface
                        visible: activeVideoUrl.length > 0 && boundToWindow
                        // Fixed pixel size, NOT Fill: this is exactly the
                        // bug videoViewerPage's own ForeignWindowControl
                        // comment warns about -- mm-renderer renders solid
                        // black if the surface it binds to hasn't already
                        // resolved to real pixel dimensions at bind time,
                        // which Fill-based layout sizing doesn't guarantee
                        // has happened yet.
                        // preferredWidth/Height wrapped in ui.px() (raw
                        // pixels, not DU -- see videoViewerPage's own
                        // fwcVideoSurface comment) so pixelWidth/pixelHeight
                        // stay readable as-is for NativeVideoPlayer.play()'s
                        // destWidth/destHeight, which mm-renderer needs in
                        // real pixels. Ternary expression (not an if/return
                        // block, and not a separate rebinding statement) is
                        // deliberate -- see videoViewerPage's own
                        // pixelWidth/pixelHeight comment for the two ways
                        // this exact pattern broke QML loading entirely
                        // before landing on this form.
                        property int maxBox: 720
                        property int pixelWidth: (currentSlideWidth <= 0 || currentSlideHeight <= 0) ? maxBox
                                : Math.round(currentSlideWidth * Math.min(maxBox / currentSlideWidth, maxBox / currentSlideHeight))
                        property int pixelHeight: (currentSlideWidth <= 0 || currentSlideHeight <= 0) ? maxBox
                                : Math.round(currentSlideHeight * Math.min(maxBox / currentSlideWidth, maxBox / currentSlideHeight))
                        preferredWidth: ui.px(pixelWidth)
                        preferredHeight: ui.px(pixelHeight)
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                        windowId: "bbportCarouselVideoSurface"
                        updatedProperties: WindowProperty.Position | WindowProperty.Size
                    }
                    Label {
                        visible: currentSlideType === "video" && !videoPlaying
                        text: "▶"
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                        textStyle.color: Color.White
                        textStyle.fontSize: FontSize.XLarge
                    }

                    // Position indicator, purely informational (not a tap
                    // target -- swiping is the only way to move between
                    // slides, confirmed reliable enough on real hardware
                    // that the fallback prev/next buttons this used to also
                    // have alongside it were removed).
                    Button {
                        visible: waitForTap
                        text: "Download carousel"
                        verticalAlignment: VerticalAlignment.Bottom
                        horizontalAlignment: HorizontalAlignment.Center
                        onClicked: loadSlides()
                    }
                    Label {
                        visible: slideCount > 1
                        text: (currentIndex + 1) + " / " + slideCount
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Top
                        topMargin: ui.du(1.5)
                        textStyle.color: Color.White
                        textStyle.base: SystemDefaults.TextStyles.SmallText
                    }

                    Container {
                        visible: loadingMore
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Bottom
                        bottomMargin: ui.du(3)
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        background: Color.create("#cc1a2026")
                        leftPadding: ui.du(1.5); rightPadding: ui.du(1.5)
                        topPadding: ui.du(0.8); bottomPadding: ui.du(0.8)
                        ActivityIndicator {
                            running: loadingMore
                            preferredWidth: ui.du(3); preferredHeight: ui.du(3)
                            rightMargin: ui.du(1)
                        }
                        Label {
                            text: "Loading carousel..."
                            textStyle.color: Color.White
                            verticalAlignment: VerticalAlignment.Center
                        }
                    }

                    Label {
                        visible: loadError
                        text: "Couldn't load the other photos/videos in this post."
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Bottom
                        bottomMargin: ui.du(3)
                        textStyle.color: Color.create("#ff6b6b")
                        multiline: true
                    }

                    attachedObjects: [
                        ArrayDataModel { id: carouselDataModel },
                        NativeVideoPlayer {
                            id: carouselVideoPlayer
                        }
                    ]
                }
            }
        },
        ComponentDefinition {
            id: conversationPage
            Page {
                id: conversationRoot
                property int emojiFrom: 0
                property int emojiTo: 0
                property bool focusAfterEmoji: false
                function openEmoji() {
                    if (!chatId || chatId !== messageListModel.roomId || isRecording || messageListModel.sending) return
                    var ed = composer.editor
                    var pos = ed.cursorPosition < 0 ? composer.text.length : ed.cursorPosition
                    emojiFrom = ed.selectedText.length ? ed.selectionStart : pos
                    emojiTo = ed.selectedText.length ? ed.selectionEnd : pos
                    navigationPane.showEmoji("write",conversationRoot,"")
                }
                function insertEmoji(key) {
                    if (!chatId || chatId !== messageListModel.roomId || isRecording || messageListModel.sending) return
                    var ed = composer.editor
                    if (emojiFrom !== emojiTo) ed.setSelection(emojiFrom,emojiTo)
                    else ed.cursorPosition = Math.min(emojiFrom,composer.text.length)
                    ed.insertPlainText(key)
                    messageListModel.rememberEmoji(key)
                    messageListModel.setDraft(chatId,composer.text)
                    focusAfterEmoji = true
                }
                function restoreInput() {
                    if (focusAfterEmoji) { focusAfterEmoji = false; composer.requestFocus() }
                }
                property bool canHide: !composer.focused && !isRecording && !attachMenuVisible
                function chatKey(key) {
                    if (!chatId || chatId !== messageListModel.roomId || composer.focused ||
                        isRecording || attachMenuVisible || messageListModel.hasEditTarget) return;
                    if (key === "n" || key === "p") {
                        if (!messageListModel.sending && !messageListModel.attachmentBusy)
                            navigationPane.adjacentChat(key === "n" ? 1 : -1);
                        return;
                    }
                    var n = messageView.dataModel.childCount([]);
                    if (!n) return;
                    if (key === "b") messageView.scrollToPosition(ScrollPosition.Beginning);
                    if (key === "t") messageView.scrollToItem([n - 1]);
                    if (key === "r") {
                        var newest = messageView.dataModel.data([0]);
                        if (newest && newest.actions && newest.eventId) {
                            newest.actions.reply();
                            composer.requestFocus();
                        }
                    }
                }
                property string contactName: ""
                property string chatId: ""
                property bool sendingWatcher: messageListModel.sending
                property string activeId: messageListModel.roomId
                onActiveIdChanged: {
                    if (chatId && !activeId && navigationPane.count() > 1 && matrixApi.loggedIn) navigationPane.closeToInbox();
                }
                onChatIdChanged: {
                    if (chatId) composer.text = messageListModel.draft;
                }
                onSendingWatcherChanged: {
                    if (sendingWatcher && chatId && beepStyle.motion) sendGlint.play();
                    if (!sendingWatcher && chatId && chatId === messageListModel.roomId && !messageListModel.draft.length)
                        composer.text = "";
                }
                property bool isRecording: false
                property string recordingPath: ""
                property double recordingStarted: 0
                property int voiceMs: 0
                property string audioError: ""
                function cancelVoice() {
                    if (!isRecording) return;
                    isRecording = false;
                    var result = audioRecorder.reset();
                    var removed = mediaManager.discardRecording(recordingPath);
                    recordingPath = "";
                    voiceMs = 0;
                    recordingStarted = 0;
                    if (!removed) audioError = "Not sent. Could not remove the local recording.";
                    else if (result !== 0) audioError = "Not sent. Recorder could not reset.";
                }
                function finishVoice() {
                    if (!isRecording) return;
                    var ms = Math.max(voiceMs, Number(audioRecorder.duration) || 0) || (Date.now() - recordingStarted);
                    isRecording = false;
                    var result = audioRecorder.reset();
                    voiceMs = 0;
                    if (result !== 0) audioError = "Recording could not be saved.";
                    else if (ms < 300) audioError = "Recording too short. Try again.";
                    else messageListModel.sendAudio(recordingPath, Math.round(ms));
                }
                property bool attachMenuVisible: false
                // sendFailed() previously had no QML listener at all -- a
                // failed send (network error, encryption error, server
                // rejection) was completely silent, since the composer
                // clears optimistically regardless of outcome. Mirrors
                // messageListModel.lastSendError (property mirror trick,
                // same reasoning as seekWatcher below) to show it here.
                property string sendErrorWatcher: messageListModel.lastSendError
                property bool sendErrorVisible: false
                onSendErrorWatcherChanged: {
                    sendErrorVisible = sendErrorWatcher.length > 0;
                }
                // Mirrors messageListModel.editTarget (property mirror trick,
                // same reasoning as sendErrorWatcher above): long-press
                // "Edit" on a message row calls setEditTarget() in C++,
                // which this page-scope watcher picks up to actually fill
                // the composer -- the delegate itself can't reach `composer`
                // by id (same isolated-context limitation as everywhere else
                // in this file).
                property variant editTargetWatcher: messageListModel.editTarget
                onEditTargetWatcherChanged: {
                    if (editTargetWatcher.eventId) {
                        composer.text = editTargetWatcher.body;
                    }
                }
                // Mirrors messageListModel.seekRequestMs so its change can be
                // reacted to at Page scope (same trick as boundRoomId below):
                // a plain property-change handler always works, whereas
                // whether a "Connections {}" element is available in this
                // Cascades/QML1 build without an extra import is unverified.
                property int seekWatcher: messageListModel.seekRequestMs
                onSeekWatcherChanged: {
                    chatAudioPlayer.seekTime(seekWatcher);
                }
                property string reelUrl: ""
                property bool reelLoading: false
                property string failedLink: ""
                property string reelReason: ""
                property bool reelError: false
                property variant reelWatcher: messageListModel.instagramVideoResult
                onReelWatcherChanged: {
                    if (!reelLoading || !reelWatcher || reelWatcher.instagramUrl !== reelUrl) return
                    reelLoading = false
                    reelUrl = ""
                    if (navigationPane.top !== conversationRoot || !chatId || chatId !== messageListModel.roomId) return
                    failedLink = reelWatcher.instagramUrl
                    reelReason = reelWatcher.reason || "Reel unavailable"
                    reelError = !reelWatcher.ok
                    if (!navigationPane.shield && !reelError) navigationPane.openVideo(reelWatcher.localFileUrl, 0, 432, 768)
                }
                property string jumpNotice: ""
                property variant jumpWatcher: messageListModel.jumpResult
                onJumpWatcherChanged: {
                    if (!jumpWatcher || !chatId || jumpWatcher.room !== chatId || navigationPane.top !== conversationRoot) return
                    jumpNotice = jumpWatcher.index < 0 ? "Original not found in recent history." : ""
                    if (jumpWatcher.index >= 0) {
                        messageView.highlightId = jumpWatcher.event
                        messageView.scrollToItem([jumpWatcher.index])
                    }
                }
                titleBar: TitleBar {
                    kind: TitleBarKind.FreeForm
                    kindProperties: FreeFormTitleBarKindProperties {
                        Container {
                            background: Color.create(beepStyle.palette.panel)
                            horizontalAlignment: HorizontalAlignment.Fill
                            preferredHeight: ui.du(8)
                            leftPadding: ui.du(1)
                            rightPadding: ui.du(1)
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            ImageButton {
                                defaultImageSource: (beepStyle.logoColor === 4 ? "asset:///sky-back.png" : beepStyle.logoColor === 3 ? "asset:///nova-back.png" : (beepStyle.logoColor === 1 ? "asset:///gum-back.png" : (beepStyle.logoColor === 2 ? "asset:///shy-back.png" : "asset:///back.png")))
                                preferredWidth: ui.du(7)
                                preferredHeight: ui.du(7)
                                verticalAlignment: VerticalAlignment.Center
                                onClicked: navigationPane.pop()
                            }
                            // Keep the title cell and timeline geometry constant across typing events.
                            Container {
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                layout: DockLayout {}
                                verticalAlignment: VerticalAlignment.Fill
                                implicitLayoutAnimationsEnabled: false
                                clipContentToBounds: true
                                ProfileName {
                                    value: navigationPane.shield ? "Super Shy" : contactName
                                    verticalAlignment: VerticalAlignment.Center
                                    budget: ui.du(59)
                                }
                                Container {
                                    id: typingBadge
                                    horizontalAlignment: HorizontalAlignment.Right
                                    verticalAlignment: VerticalAlignment.Center
                                    opacity: !navigationPane.shield && messageListModel.typingText.length > 0 ? 1 : 0
                                    implicitLayoutAnimationsEnabled: false
                                    touchPropagationMode: TouchPropagationMode.None
                                    background: Color.create(beepStyle.palette.panel)
                                    leftPadding: ui.du(0.8)
                                    rightPadding: ui.du(0.5)
                                    Label {
                                        text: "Typing..."
                                        textStyle.base: SystemDefaults.TextStyles.SmallText
                                        textStyle.color: Color.create(beepStyle.palette.accent)
                                    }
                                }
                            }
                            ImageButton {
                                defaultImageSource: (beepStyle.logoColor === 4 ? "asset:///sky-menu.png" : beepStyle.logoColor === 3 ? "asset:///nova-menu.png" : (beepStyle.logoColor === 1 ? "asset:///gum-menu.png" : (beepStyle.logoColor === 2 ? "asset:///shy-menu.png" : "asset:///menu.png")))
                                preferredWidth: ui.du(7)
                                preferredHeight: ui.du(7)
                                verticalAlignment: VerticalAlignment.Center
                                onClicked: navigationPane.push(settingsPage.createObject())
                            }
                        }
                    }
                }
                Container {
                    layout: DockLayout {}
                    background: Color.create(beepStyle.palette.base)

                    Button {
                        visible: navigationPane.shield
                        text: "Super Shy   /   Reveal chat"
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Center
                        onClicked: notifications.toggleShy()
                    }
                    Container {
                        visible: !navigationPane.shield
                        layout: StackLayout {}
                        verticalAlignment: VerticalAlignment.Fill
                        horizontalAlignment: HorizontalAlignment.Fill
                        Container {
                            visible: beepStyle.eta.length > 0 && !messageListModel.hasEditTarget && !isRecording
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            horizontalAlignment: HorizontalAlignment.Fill
                            background: Color.create(beepStyle.palette.panel)
                            Button {
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                text: "Insert ETA   /   " + beepStyle.eta
                                enabled: !messageListModel.sending && !messageListModel.attachmentBusy
                                onClicked: {
                                    if (navigationPane.shield || !chatId || chatId !== messageListModel.roomId ||
                                            navigationPane.top !== conversationRoot || messageListModel.sending) return;
                                    var value = beepStyle.takeEta();
                                    if (!value) return;
                                    composer.text = composer.text + (composer.text.length ? " " : "") + value;
                                    messageListModel.setDraft(chatId, composer.text);
                                    composer.requestFocus();
                                    composer.editor.cursorPosition = composer.text.length;
                                }
                            }
                            Button {
                                text: "Skip"
                                preferredWidth: ui.du(11)
                                onClicked: beepStyle.takeEta()
                            }
                        }
                        Label {
                            text: syncEngine.reconnecting ? "Reconnecting..." : "Loading earlier messages..."
                            visible: messageListModel.loadingHistory || syncEngine.reconnecting
                            horizontalAlignment: HorizontalAlignment.Center
                            topMargin: ui.du(0.5)
                            textStyle.base: SystemDefaults.TextStyles.SmallText
                            textStyle.color: Color.create(beepStyle.palette.muted)
                        }
                        ListView {
                            id: messageView
                            property variant bodyStyle: emojiStyle.style
                            property string reactionPulse: messageListModel.reactingEvent
                            property string reactionImage: Art.emojiAsset(messageListModel.defaultReaction)
                            property int mediaPulse: messageListModel.mediaTapSerial
                            onMediaPulseChanged: {
                                if (!chatId || navigationPane.top !== conversationRoot || navigationPane.shield || attachMenuVisible) return
                                var row = messageListModel.mediaTapRow(chatId)
                                if (row >= 0) openMedia(dataModel.data([row]))
                            }
                            function chooseReaction(id) {
                                if (id && chatId && chatId === messageListModel.roomId)
                                    navigationPane.showEmoji("react",conversationRoot,id)
                            }
                            property variant media: mediaManager
                            property string activeRoom: chatId
                            property bool prefetch: mediaManager.automatic && navigationPane.top === conversationRoot
                            function bubbleAvatar(uri) {
                                return uri ? media.avatar(uri, prefetch) : "";
                            }
                            property bool canSwipe: !isRecording && !messageListModel.hasEditTarget && !attachMenuVisible
                            property double lastSwipe: 0
                            property string highlightId: ""
                            function readText(body) {
                                if (!body || navigationPane.top !== conversationRoot) return
                                messageListModel.cancelBubbleTap()
                                var reader = fullTextPage.createObject()
                                reader.bodyText = body
                                navigationPane.push(reader)
                            }
                            function jump(target) {
                                if (!target || !chatId || chatId !== messageListModel.roomId || Date.now()-lastSwipe < 280) return
                                messageListModel.cancelBubbleTap()
                                lastSwipe = Date.now()
                                jumpNotice = "Finding original..."
                                messageListModel.jumpToOriginal(chatId, target)
                            }
                            function fetch(eventId, manual) {
                                if (chatId && eventId && chatId === messageListModel.roomId)
                                    messageListModel.requestMedia(chatId, eventId, manual);
                            }
                            function focusReply() {
                                messageListModel.cancelBubbleTap()
                                lastSwipe = Date.now();
                                composer.requestFocus();
                            }
                            dataModel: messageListModel.model
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            bottomPadding: ui.du(0.7)
                            leftPadding: ui.du(1); rightPadding: ui.du(1); topPadding: ui.du(1)

                            // Row zero is the newest bubble. Let Cascades anchor it while
                            // the variable-height delegates are still being measured.
                            layout: StackListLayout {
                                orientation: LayoutOrientation.BottomToTop
                            }
                            stickToEdgePolicy: ListViewStickToEdgePolicy.Beginning
                            attachedObjects: [
                                ListScrollStateHandler {
                                    id: historyScrollHandler
                                    onAtEndChanged: {
                                        if (atEnd && chatId && chatId === messageListModel.roomId)
                                            messageListModel.loadOlderMessages();
                                    }
                                }
                            ]

                            // Row taps: routed through the list's own triggered() signal
                            // rather than a touch/gesture handler on a child inside the
                            // delegate, which didn't fire reliably here. Runs in the Page's
                            // scope, so chatAudioPlayer/navigationPane (both siblings on
                            // the Page, not context properties) are safely reachable.
                            onTriggered: {
                                var item = dataModel.data(indexPath);
                                if (!item) return;
                                if (Date.now() - messageView.lastSwipe < 280) return;
                                if (!chatId || navigationPane.top !== conversationRoot || navigationPane.shield || item.isRedacted) return
                                var media = !!(item.instagramUrl || item.mediaMxc || item.mediaLocalUrl)
                                if (!item.eventId) { if (media) openMedia(item); return }
                                messageListModel.bubbleTap(chatId,item.eventId,media)
                            }
                            function openMedia(item) {
                                if (!item || item.isRedacted || !chatId || chatId !== messageListModel.roomId) return
                                if (!(item.instagramUrl && /\/reels?\//.test(item.instagramUrl)) && (item.mediaDownloadFailed || item.mediaDeferred) && item.mediaMxc && !item.mediaLocalUrl) {
                                    messageView.fetch(item.eventId, true);
                                    return;
                                }
                                // A Matrix video attachment may also carry a Reel permalink.
                                if (item.msgtype === "m.video" && item.mediaMxc && item.instagramUrl) {
                                    if (item.mediaLocalUrl) {
                                        mediaManager.openVideoExternally(item.mediaLocalUrl)
                                        return
                                    }
                                    if (!item.mediaDownloadFailed) {
                                        messageView.fetch(item.eventId, true)
                                        return
                                    }
                                }
                                var isReel = item.instagramUrl && item.instagramUrl.length > 0
                                        && /\/reels?\//.test(item.instagramUrl);
                                // Instagram's own share action puts this query
                                // parameter on the link only when the user shared one
                                // specific slide from WITHIN a carousel they were
                                // viewing (confirmed against a real carousel-slide
                                // share payload -- see conversation); a plain single-
                                // image/video post never has it. That's the signal for
                                // "open the swipeable gallery" instead of just this one
                                // image, since the attached media here is only ever
                                // that one slide -- the rest of the carousel has to be
                                // fetched separately (see openInstagramCarousel()).
                                var isCarouselSlide = item.instagramUrl && item.instagramUrl.length > 0
                                        && item.instagramUrl.indexOf("carousel_share_child_media_id") >= 0;
                                if (item.msgtype === "m.image" && item.mediaLocalUrl && item.mediaLocalUrl.length > 0 && isCarouselSlide && !isReel) {
                                    navigationPane.openInstagramCarousel(item.instagramUrl, "image", item.mediaLocalUrl);
                                } else if (item.msgtype === "m.image" && item.mediaLocalUrl && item.mediaLocalUrl.length > 0 && !isReel) {
                                    navigationPane.openImage(item.mediaLocalUrl);
                                } else if (item.msgtype === "m.video" && item.mediaLocalUrl && item.mediaLocalUrl.length > 0 && !isReel) {
                                    // Trial: see the reelWatcher branch above. Revert with
                                    // navigationPane.openVideo(item.mediaLocalUrl,
                                    // item.mediaDuration, item.mediaWidth, item.mediaHeight).
                                    mediaManager.openVideoExternally(item.mediaLocalUrl);
                                } else if (item.instagramUrl && item.instagramUrl.length > 0) {
                                    if (reelLoading || navigationPane.top !== conversationRoot) return
                                    reelError = false
                                    reelUrl = item.instagramUrl
                                    reelLoading = true
                                    var cached = mediaManager.fetchInstagramVideo(reelUrl)
                                    if (cached && cached.length && reelLoading) {
                                        reelLoading = false
                                        reelUrl = ""
                                        navigationPane.openVideo(cached, 0, 432, 768)
                                    }
                                } else if (item.msgtype === "m.audio" && item.mediaLocalUrl && item.mediaLocalUrl.length > 0) {
                                    if (item.eventId === messageListModel.playingAudioEventId && messageListModel.audioIsPlaying) {
                                        chatAudioPlayer.pause();
                                    } else {
                                        messageListModel.playingAudioEventId = item.eventId;
                                        chatAudioPlayer.sourceUrl = item.mediaLocalUrl;
                                        chatAudioPlayer.play();
                                    }
                                }
                                // A plain m.text message with no media/reel action has no
                                // single-tap behavior at all -- replying is long-press-only
                                // now (see the "Reply" contextAction below).
                            }

                            // Three approaches to per-row bubble alignment were tried and all
                            // failed on-device: (1) a single delegate whose bubble's own
                            // horizontalAlignment was bound to ListItemData.isOutgoing; (2)
                            // two ListItemComponent types picked via a ListView-level
                            // itemType() function (confirmed via a temporary debug label that
                            // ListItemData.isOutgoing itself was correct per row, so itemType()
                            // just never dispatched on it); (3) two full MessageBubbleContent
                            // copies as DockLayout siblings, one hardcoded Right + visible:
                            // ListItemData.isOutgoing, one hardcoded Left + visible:
                            // !ListItemData.isOutgoing -- still always rendered left, which
                            // means overriding a built-in property (horizontalAlignment, or
                            // even visible) at the instantiation site of a custom component
                            // from another file isn't reliable here either.
                            //
                            // What IS proven reliable on-device (same screenshot: the sender
                            // avatar/name Container correctly appears only on incoming rows)
                            // is a plain "visible" binding on an INLINE Container declared
                            // directly in this same delegate. So this drops horizontalAlignment
                            // (and any property override on MessageBubbleContent) entirely: a
                            // single un-touched MessageBubbleContent sits in a left-to-right
                            // StackLayout between two plain spacer Containers, and only one
                            // spacer's "visible" (hence its spaceQuota participation -- Cascades
                            // fully excludes an invisible node from layout) is ever true,
                            // pushing the bubble to whichever side is actually empty.
                            listItemComponents: [
                                ListItemComponent {
                                    type: ""
                                    Container {
                                        horizontalAlignment: HorizontalAlignment.Fill
                                        topMargin: ui.du(0.8)
                                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                        id: messageRow
                                        property variant hostList: messageRow.ListItem.view
                                        property string downloadId: hostList && hostList.prefetch && messageRow.ListItem.initialized && ListItemData.mediaDeferred && !ListItemData.mediaDownloadFailed ? (ListItemData.eventId || "") : ""
                                        onDownloadIdChanged: { if (downloadId) hostList.fetch(downloadId, false); }
                                        property real startX: 0
                                        property real startY: 0
                                        property string dragId: ""
                                        property string rowIdentity: ListItemData.eventId || ""
                                        onRowIdentityChanged: dragId = ""
                                        // Do not move the measured delegate. A ListView can take
                                        // ownership mid-gesture without delivering the final up.
                                        onTouchCapture: {
                                            if (event.isDown()) {
                                                startX = event.windowX
                                                startY = event.windowY
                                                dragId = hostList && hostList.canSwipe ? rowIdentity : ""
                                            } else if (dragId.length) {
                                                var dx = startX - event.windowX
                                                var dy = Math.abs(event.windowY - startY)
                                                if (event.isCancel() || !hostList || !hostList.canSwipe || dragId !== rowIdentity ||
                                                        dy > ui.du(4) || dx < -ui.du(2) || (dy > ui.du(2) && dy > dx)) {
                                                    dragId = ""
                                                } else if (dx >= ui.du(6) && dx > 1.8 * dy && ListItemData.actions) {
                                                    dragId = ""
                                                    ListItemData.actions.reply()
                                                    hostList.focusReply()
                                                } else if (event.isUp()) dragId = ""
                                            }
                                        }
                                        // Long-press "Reply", take 3. The first two attempts
                                        // both had the ActionItem's onTriggered try to reach OUT
                                        // by name (messageListModel directly, then a same-document
                                        // id bridge) -- both confirmed dead, since a delegate's
                                        // isolated context can't resolve either identifier.
                                        // This one never needs to: ListItemData.actions is a
                                        // MessageRowActions* (see messagelistmodel.hpp) that
                                        // MessageListModel already stashed into this row's own
                                        // data, so it's reached purely through ListItemData --
                                        // the one thing this scope has always been able to see --
                                        // and the actual call into MessageListModel happens
                                        // entirely in C++ (that object holds a real pointer to
                                        // it), with no QML/JS scope lookup involved at all.
                                        contextActions: [
                                            ActionSet {
                                                title: "Actions"
                                                ActionItem {
                                                    title: "Read full text"
                                                    enabled: ListItemData.msgtype === "m.text"
                                                    onTriggered: { if (messageRow.hostList) messageRow.hostList.readText(ListItemData.body) }
                                                }
                                                ActionItem {
                                                    title: "Reply"
                                                    onTriggered: ListItemData.actions.reply()
                                                }
                                                ActionItem {
                                                    title: "React with..."
                                                    imageSource: "asset:///emoji/1f430.png"
                                                    enabled: !!ListItemData.eventId && !ListItemData.isRedacted
                                                    onTriggered: { if (messageRow.hostList) messageRow.hostList.chooseReaction(messageRow.rowIdentity) }
                                                }
                                                ActionItem {
                                                    title: "Edit"
                                                    onTriggered: ListItemData.actions.edit()
                                                }
                                                ActionItem {
                                                    title: "Copy"
                                                    onTriggered: ListItemData.actions.copy()
                                                }
                                                ActionItem {
                                                    title: "Delete"
                                                    enabled: !!ListItemData.eventId && !ListItemData.isRedacted
                                                    onTriggered: ListItemData.actions.remove()
                                                }
                                            }
                                        ]
                                        Container {
                                            visible: ListItemData.isOutgoing
                                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                        }
                                        Container {
                                            layout: DockLayout {}
                                            MessageBubbleContent {
                                                chatStyle: messageRow.hostList ? messageRow.hostList.bodyStyle : SystemDefaults.TextStyles.PrimaryText
                                                onQuoteTapped: { if (messageRow.hostList) messageRow.hostList.jump(target) }
                                                avatarSource: ListItemData.senderAvatarLocalUrl || (messageRow.hostList && messageRow.ListItem.initialized && !ListItemData.isOutgoing && ListItemData.isGroupChat && ListItemData.senderAvatarMxc ? messageRow.hostList.bubbleAvatar(ListItemData.senderAvatarMxc) : "")
                                            }
                                            ImageView {
                                                visible: !!messageRow.hostList && !!messageRow.rowIdentity && messageRow.hostList.reactionPulse === messageRow.rowIdentity
                                                imageSource: messageRow.hostList ? messageRow.hostList.reactionImage : ""
                                                loadEffect: ImageViewLoadEffect.None
                                                horizontalAlignment: HorizontalAlignment.Right
                                                verticalAlignment: VerticalAlignment.Center
                                                touchPropagationMode: TouchPropagationMode.None
                                                preferredWidth: ui.du(3.5)
                                                preferredHeight: ui.du(3.5)
                                            }
                                            Container {
                                                visible: messageRow.hostList && messageRow.rowIdentity.length > 0 && messageRow.hostList.highlightId === messageRow.rowIdentity
                                                preferredWidth: ui.du(0.5)
                                                verticalAlignment: VerticalAlignment.Fill
                                                horizontalAlignment: HorizontalAlignment.Left
                                                background: Color.create(beepStyle.palette.accent)
                                                touchPropagationMode: TouchPropagationMode.None
                                            }
                                        }
                                        Container {
                                            visible: !ListItemData.isOutgoing
                                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                        }
                                    }
                                }
                            ]
                        }
                        Container {
                        horizontalAlignment: HorizontalAlignment.Fill
                        layout: StackLayout { orientation: LayoutOrientation.TopToBottom }

                        Container {
                            visible: messageListModel.attachmentBusy
                            horizontalAlignment: HorizontalAlignment.Fill
                            background: Color.create(beepStyle.palette.panel)
                            Label {
                                text: "Sending attachment..."
                                horizontalAlignment: HorizontalAlignment.Center
                                textStyle.base: SystemDefaults.TextStyles.SmallText
                                textStyle.color: Color.create(beepStyle.palette.muted)
                            }
                        }
                        Container {
                            visible: sendErrorVisible || audioError.length > 0
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            leftPadding: ui.du(1); rightPadding: ui.du(1)
                            topPadding: ui.du(0.6); bottomPadding: ui.du(0.6)
                            background: Color.create("#592B43")
                            Label {
                                text: audioError || sendErrorWatcher
                                multiline: true
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                textStyle.base: SystemDefaults.TextStyles.SmallText
                                textStyle.color: Color.White
                            }
                            Button {
                                imageSource: "asset:///close.png"
                                appearance: ControlAppearance.Plain
                                preferredWidth: ui.du(7)
                                onClicked: { sendErrorVisible = false; audioError = ""; }
                            }
                        }
                        Container {
                            id: replyBanner
                            // Reply target staged by tapping a message with no other
                            // tap action (see messageView.onTriggered above), or via
                            // long-press "Reply". Cleared either by the "✕" here or
                            // automatically once sendText() consumes it. Styled like a
                            // quote block (colored left bar + sender name + preview)
                            // rather than plain text, so it reads as "this is what
                            // you're replying to" at a glance -- the same visual
                            // language as the reply-preview already shown above
                            // received replies in MessageBubbleContent.qml.
                            //
                            // visible popping straight from false to true (instant
                            // layout inclusion, per Cascades excluding hidden nodes
                            // entirely) read as an abrupt/mechanical appearance -- a
                            // quick fade-in softens it without touching layout timing,
                            // which isn't something this Cascades build lets QML
                            // animate directly.
                            visible: messageListModel.hasReplyTarget
                            attachedObjects: [
                                FadeTransition {
                                    id: replyFadeIn
                                    fromOpacity: 0.0
                                    toOpacity: 1.0
                                    duration: 180
                                }
                            ]
                            onVisibleChanged: {
                                if (visible && beepStyle.motion) replyFadeIn.play();
                            }
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            leftPadding: ui.du(1); rightPadding: ui.du(1)
                            topPadding: ui.du(0.6); bottomPadding: ui.du(0.6)
                            background: Color.create(beepStyle.palette.panel)
                            Container {
                                preferredWidth: ui.du(0.5)
                                background: Color.create(beepStyle.palette.button)
                                rightMargin: ui.du(0.8)
                            }
                            Container {
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                ProfileName {
                                    value: "Reply to " + (messageListModel.replyTarget.senderShort || "")
                                    small: true
                                    ink: Color.create(beepStyle.palette.muted)
                                    budget: ui.du(64)
                                }
                                ProfileName {
                                    value: (messageListModel.replyTarget.bodyPreview || "").substring(0,128)
                                    budget: ui.du(64)
                                    heavy: false
                                    ink: Color.create(beepStyle.palette.secondary)
                                }
                            }
                            ImageButton {
                                defaultImageSource: (beepStyle.logoColor === 4 ? "asset:///sky-close.png" : beepStyle.logoColor === 3 ? "asset:///nova-close.png" : (beepStyle.logoColor === 1 ? "asset:///gum-close.png" : (beepStyle.logoColor === 2 ? "asset:///shy-close.png" : "asset:///close.png")))
                                preferredWidth: ui.du(7)
                                preferredHeight: ui.du(7)
                                minWidth: ui.du(7)
                                maxWidth: ui.du(7)
                                minHeight: ui.du(7)
                                maxHeight: ui.du(7)
                                verticalAlignment: VerticalAlignment.Center
                                onClicked: messageListModel.clearReplyTarget()
                            }
                        }
                        Container {
                            id: editBanner
                            // Same shape/behavior as replyBanner above, for long-press
                            // "Edit" -- see editTargetWatcher at Page (NavigationPane)
                            // scope for how composer.text actually gets filled: a
                            // delegate's contextAction can reach ListItemData.actions
                            // (hence MessageListModel, in C++) but not this Container's
                            // sibling `composer` by id, so setEditTarget() just stages the
                            // data and this watcher (which CAN see composer) fills it in.
                            visible: messageListModel.hasEditTarget
                            attachedObjects: [
                                FadeTransition {
                                    id: editFadeIn
                                    fromOpacity: 0.0
                                    toOpacity: 1.0
                                    duration: 180
                                }
                            ]
                            onVisibleChanged: {
                                if (visible && beepStyle.motion) editFadeIn.play();
                            }
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            leftPadding: ui.du(1); rightPadding: ui.du(1)
                            topPadding: ui.du(0.6); bottomPadding: ui.du(0.6)
                            background: Color.create(beepStyle.palette.panel)
                            Container {
                                preferredWidth: ui.du(0.5)
                                background: Color.create(beepStyle.palette.accent)
                                rightMargin: ui.du(0.8)
                            }
                            Label {
                                text: "Editing message"
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                textStyle.base: SystemDefaults.TextStyles.SmallText
                                textStyle.fontWeight: FontWeight.Bold
                                textStyle.color: Color.create(beepStyle.palette.accent)
                            }
                            ImageButton {
                                defaultImageSource: (beepStyle.logoColor === 4 ? "asset:///sky-close.png" : beepStyle.logoColor === 3 ? "asset:///nova-close.png" : (beepStyle.logoColor === 1 ? "asset:///gum-close.png" : (beepStyle.logoColor === 2 ? "asset:///shy-close.png" : "asset:///close.png")))
                                preferredWidth: ui.du(7)
                                preferredHeight: ui.du(7)
                                minWidth: ui.du(7)
                                maxWidth: ui.du(7)
                                minHeight: ui.du(7)
                                maxHeight: ui.du(7)
                                verticalAlignment: VerticalAlignment.Center
                                onClicked: {
                                    messageListModel.clearEditTarget();
                                    composer.text = "";
                                }
                            }
                        }
                        Container {
                            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                            leftPadding: ui.du(1); rightPadding: ui.du(1)
                            topPadding: ui.du(1); bottomPadding: ui.du(1)
                            background: Color.create(beepStyle.palette.panel)

                            VoiceTape {
                                visible: isRecording
                                elapsedMs: conversationRoot.voiceMs
                                canSend: conversationRoot.isRecording && conversationRoot.chatId.length > 0 &&
                                         conversationRoot.chatId === messageListModel.roomId && !messageListModel.sending
                                onCancelRequested: conversationRoot.cancelVoice()
                                onSendRequested: {
                                    if (canSend) conversationRoot.finishVoice()
                                }
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            }
                            ImageButton {
                                visible: !isRecording
                                defaultImageSource: (beepStyle.logoColor === 4 ? "asset:///sky-plus.png" : beepStyle.logoColor === 3 ? "asset:///nova-plus.png" : (beepStyle.logoColor === 1 ? "asset:///gum-plus.png" : (beepStyle.logoColor === 2 ? "asset:///shy-plus.png" : "asset:///plus.png")))
                                preferredWidth: ui.du(7)
                                preferredHeight: ui.du(7)
                                minHeight: ui.du(7)
                                maxHeight: ui.du(7)
                                verticalAlignment: VerticalAlignment.Center
                                enabled: !isRecording && !messageListModel.attachmentBusy
                                onClicked: attachMenuVisible = true
                            }
                            ImageButton {
                                visible: !isRecording
                                defaultImageSource: "asset:///emoji/1f430.png"
                                accessibility.name: "Insert emoji"
                                preferredWidth: ui.du(6); preferredHeight: ui.du(6)
                                verticalAlignment: VerticalAlignment.Center
                                enabled: !isRecording && !messageListModel.sending
                                onClicked: conversationRoot.openEmoji()
                            }
                            TextArea {
                                id: composer
                                visible: !isRecording
                                textStyle.base: emojiStyle.style
                                textFormat: TextFormat.Plain
                                preferredHeight: ui.du(text.indexOf("\n") >= 0 ? 11 : 7)
                                minHeight: ui.du(7)
                                maxHeight: ui.du(11)
                                property bool shiftHeld: false
                                onFocusedChanged: { if (!focused) shiftHeld = false; }
                                keyListeners: [
                                    KeyListener {
                                        onKeyPressed: {
                                            if (beepStyle.shiftKey(event.keycap) || beepStyle.shiftKey(event.key))
                                                composer.shiftHeld = true;
                                        }
                                        onKeyReleased: {
                                            if (beepStyle.shiftKey(event.keycap) || beepStyle.shiftKey(event.key) || !event.shiftPressed)
                                                composer.shiftHeld = false;
                                        }
                                    }
                                ]
                                verticalAlignment: VerticalAlignment.Center
                                input {
                                    submitKey: composer.shiftHeld ? SubmitKey.Default : SubmitKey.Send
                                    onSubmitted: {
                                        if (!composer.shiftHeld && chatId && chatId === messageListModel.roomId && !isRecording && !messageListModel.sending)
                                            messageListModel.sendText(composer.text);
                                    }
                                }
                                hintText: messageListModel.sending ? "Sending..." : "Message"
                                enabled: !messageListModel.sending && !isRecording
                                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                onTextChanging: {
                                    if (chatId && chatId === messageListModel.roomId) {
                                        messageListModel.setDraft(chatId, composer.text);
                                        messageListModel.setTypingActive(composer.text.length > 0);
                                    }
                                }
                            }
                            Container {
                                visible: !isRecording
                                layout: DockLayout {}
                                verticalAlignment: VerticalAlignment.Center
                                ImageButton {
                                    preferredWidth: ui.du(7)
                                    preferredHeight: ui.du(7)
                                    minHeight: ui.du(7)
                                    maxHeight: ui.du(7)
                                    verticalAlignment: VerticalAlignment.Center
                                    defaultImageSource: (composer.text.length > 0 ? (beepStyle.logoColor === 4 ? "asset:///sky-send.png" : beepStyle.logoColor === 3 ? "asset:///nova-send.png" : (beepStyle.logoColor === 1 ? "asset:///gum-send.png" : (beepStyle.logoColor === 2 ? "asset:///shy-send.png" : "asset:///send.png"))) : (beepStyle.logoColor === 4 ? "asset:///sky-mic.png" : beepStyle.logoColor === 3 ? "asset:///nova-mic.png" : (beepStyle.logoColor === 1 ? "asset:///gum-mic.png" : (beepStyle.logoColor === 2 ? "asset:///shy-mic.png" : "asset:///mic.png"))))
                                    accessibility.name: (composer.text.length ? "Send message" : "Record voice message")
                                    enabled: !isRecording && !messageListModel.sending && (composer.text.length > 0 || !messageListModel.attachmentBusy)
                                    onClicked: {
                                        if (isRecording || !chatId || chatId !== messageListModel.roomId) return;
                                        audioError = "";
                                        if (composer.text.length > 0) messageListModel.sendText(composer.text);
                                        else {
                                            recordingPath = mediaManager.newRecordingPath();
                                            audioRecorder.outputUrl = "file://" + recordingPath;
                                            voiceMs = 0;
                                            recordingStarted = Date.now();
                                            isRecording = (audioRecorder.record() === 0);
                                            if (!isRecording) {
                                                mediaManager.discardRecording(recordingPath);
                                                audioError = "Cannot record. Check microphone access.";
                                            }
                                        }
                                    }
                                }
                                ImageView {
                                    imageSource: "asset:///spark.png"
                                    preferredWidth: ui.du(2.5)
                                    preferredHeight: ui.du(2.5)
                                    horizontalAlignment: HorizontalAlignment.Right
                                    opacity: 0
                                    touchPropagationMode: TouchPropagationMode.None
                                    animations: [
                                        SequentialAnimation {
                                            id: sendGlint
                                            FadeTransition { fromOpacity: 0; toOpacity: 1; duration: 80 }
                                            FadeTransition { fromOpacity: 1; toOpacity: 0; duration: 300 }
                                        }
                                    ]
                                }
                            }
                        }
                        }
                    }

                    // Declared last among this DockLayout's children so they
                    // paint on top of messageView -- Cascades stacks
                    // same-position DockLayout siblings in declaration order,
                    // and messageView (declared above) was covering these at
                    // their old position right after the titleBar, right
                    // where the top of the message list also sits.
                    Container {
                        // Shown while a tapped Reel is being fetched (see
                        // messageView.onTriggered below, which sets
                        // reelLoading true when fetchInstagramVideo() didn't
                        // return an already-cached path) -- otherwise a tap
                        // gave zero feedback until the video popped open
                        // (or silently didn't, on failure), which looked
                        // like nothing happened.
                        visible: !navigationPane.shield && reelLoading
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Top
                        topMargin: ui.du(2)
                        background: Color.create(beepStyle.palette.incoming)
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        leftPadding: ui.du(1.5); rightPadding: ui.du(1.5)
                        topPadding: ui.du(0.8); bottomPadding: ui.du(0.8)
                        ActivityIndicator {
                            running: reelLoading
                            preferredWidth: ui.du(3); preferredHeight: ui.du(3)
                            rightMargin: ui.du(1)
                        }
                        Label {
                            text: "Preparing reel..."
                            textStyle.color: Color.White
                            verticalAlignment: VerticalAlignment.Center
                        }
                    }
                    Container {
                        // Reel fetch failed (Instagram page scraping is
                        // fragile by nature -- see
                        // MediaManager::fetchInstagramVideo()). Stays up
                        // until the next Reel tap rather than auto-hiding
                        // after a delay, to avoid a QML Timer element here.
                        visible: !navigationPane.shield && (reelError || jumpNotice.length > 0)
                        gestureHandlers: [ TapHandler { onTapped: { if (!jumpNotice && reelError && failedLink) mediaManager.openInstagram(failedLink); jumpNotice = ""; reelError = false; messageListModel.jumpCancel() } } ]
                        horizontalAlignment: HorizontalAlignment.Center
                        verticalAlignment: VerticalAlignment.Top
                        topMargin: ui.du(2)
                        background: Color.create("#592B43")
                        layout: StackLayout {}
                        leftPadding: ui.du(1.5); rightPadding: ui.du(1.5)
                        topPadding: ui.du(0.8); bottomPadding: ui.du(0.8)
                        Label {
                            text: jumpNotice || (reelReason + "\nTap here to open Instagram")
                            multiline: true
                            textStyle.color: Color.White
                        }
                    }

                    // "Attach" menu (📎 tap): a plain overlay rather than a
                    // pushed Sheet page, so it's a one-tap dismiss and never
                    // interrupts the composer's focus/scroll state. Declared
                    // last (see the comment on the reel indicators above) so
                    // it paints on top of everything, including those.
                    Container {
                        visible: !navigationPane.shield && attachMenuVisible
                        horizontalAlignment: HorizontalAlignment.Fill
                        verticalAlignment: VerticalAlignment.Fill
                        layout: DockLayout {}
                        onTouch: {
                            if (event.isUp()) attachMenuVisible = false;
                        }
                        // Dimmed backdrop, kept as its own node instead of a
                        // background+opacity on this whole Container -- that
                        // opacity would have cascaded to the panel below too
                        // (a Cascades Container's opacity applies to its
                        // whole subtree), washing out the menu itself along
                        // with the chat behind it instead of just dimming
                        // the backdrop.
                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            verticalAlignment: VerticalAlignment.Fill
                            background: Color.create("#000000")
                            opacity: 0.55
                        }
                        Container {
                            horizontalAlignment: HorizontalAlignment.Fill
                            verticalAlignment: VerticalAlignment.Bottom
                            background: Color.create(beepStyle.palette.panel)
                            layout: StackLayout {}
                            topPadding: ui.du(1); bottomPadding: ui.du(1)
                            Container {
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                leftPadding: ui.du(2); rightPadding: ui.du(2)
                                topPadding: ui.du(1); bottomPadding: ui.du(1)
                                onTouch: {
                                    if (!event.isUp()) return;
                                    attachMenuVisible = false;
                                    imagePicker.open();
                                }
                                EmojiIcon { emoji: "📷"; iconSize: ui.du(3); rightMargin: ui.du(1.5); verticalAlignment: VerticalAlignment.Center }
                                Label { text: "Picture"; verticalAlignment: VerticalAlignment.Center; textStyle.color: Color.White; textStyle.base: SystemDefaults.TextStyles.PrimaryText }
                            }
                            Container {
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                leftPadding: ui.du(2); rightPadding: ui.du(2)
                                topPadding: ui.du(1); bottomPadding: ui.du(1)
                                onTouch: {
                                    if (!event.isUp()) return;
                                    attachMenuVisible = false;
                                    videoPicker.open();
                                }
                                EmojiIcon { emoji: "🎬"; iconSize: ui.du(3); rightMargin: ui.du(1.5); verticalAlignment: VerticalAlignment.Center }
                                Label { text: "Video"; verticalAlignment: VerticalAlignment.Center; textStyle.color: Color.White; textStyle.base: SystemDefaults.TextStyles.PrimaryText }
                            }
                            Container {
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                leftPadding: ui.du(2); rightPadding: ui.du(2)
                                topPadding: ui.du(1); bottomPadding: ui.du(1)
                                onTouch: {
                                    if (!event.isUp()) return;
                                    attachMenuVisible = false;
                                    audioPicker.open();
                                }
                                EmojiIcon { emoji: "🎵"; iconSize: ui.du(3); rightMargin: ui.du(1.5); verticalAlignment: VerticalAlignment.Center }
                                Label { text: "Audio"; verticalAlignment: VerticalAlignment.Center; textStyle.color: Color.White; textStyle.base: SystemDefaults.TextStyles.PrimaryText }
                            }
                            Container {
                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                leftPadding: ui.du(2); rightPadding: ui.du(2)
                                topPadding: ui.du(1); bottomPadding: ui.du(1)
                                onTouch: {
                                    if (!event.isUp()) return;
                                    attachMenuVisible = false;
                                    filePicker.open();
                                }
                                EmojiIcon { emoji: "📄"; iconSize: ui.du(3); rightMargin: ui.du(1.5); verticalAlignment: VerticalAlignment.Center }
                                Label { text: "File"; verticalAlignment: VerticalAlignment.Center; textStyle.color: Color.White; textStyle.base: SystemDefaults.TextStyles.PrimaryText }
                            }
                        }
                    }

                    // So an incoming (or in-progress) device verification is
                    // reachable from inside a conversation too, not just the
                    // inbox -- see VerificationOverlay.qml.
                    VerificationOverlay {}
                }

                attachedObjects: [
                    FilePicker {
                        id: imagePicker
                        type: FileType.Picture
                        title: "Choose a photo"
                        mode: FilePickerMode.Picker
                        onFileSelected: {
                            if (selectedFiles.length > 0) {
                                messageListModel.sendImage(selectedFiles[0]);
                            }
                        }
                    },
                    FilePicker {
                        id: videoPicker
                        type: FileType.Video
                        title: "Choose a video"
                        mode: FilePickerMode.Picker
                        onFileSelected: {
                            if (selectedFiles.length > 0) {
                                messageListModel.sendVideo(selectedFiles[0]);
                            }
                        }
                    },
                    FilePicker {
                        id: audioPicker
                        type: FileType.Music
                        title: "Choose an audio file"
                        mode: FilePickerMode.Picker
                        onFileSelected: {
                            if (selectedFiles.length > 0) {
                                messageListModel.sendAudioFile(selectedFiles[0]);
                            }
                        }
                    },
                    FilePicker {
                        id: filePicker
                        type: FileType.Document | FileType.Other
                        title: "Choose a file"
                        mode: FilePickerMode.Picker
                        onFileSelected: {
                            if (selectedFiles.length > 0) {
                                messageListModel.sendFile(selectedFiles[0]);
                            }
                        }
                    },
                    AudioRecorder {
                        id: audioRecorder
                        statusInterval: 100
                        onDurationChanged: {
                            if (conversationRoot.isRecording)
                                conversationRoot.voiceMs = Math.max(conversationRoot.voiceMs, Number(audioRecorder.duration) || 0)
                        }
                        onError: {
                            if (conversationRoot.isRecording) {
                                conversationRoot.cancelVoice()
                                if (!conversationRoot.audioError) conversationRoot.audioError = "Recording interrupted. Nothing sent."
                            }
                        }
                    },
                    MediaPlayer {
                        id: chatAudioPlayer
                        // Read chatAudioPlayer.xxx explicitly (matching the pattern in
                        // bb.multimedia's own MediaPlayer.hpp QML example) rather than the
                        // bare signal argument -- Cascades' own docs warn that for some
                        // property-changed signals the argument doesn't reliably reflect the
                        // current value in QML and to re-read the property instead.
                        onMediaStateChanged: {
                            messageListModel.audioIsPlaying = (chatAudioPlayer.mediaState === MediaState.Started);
                            if (chatAudioPlayer.mediaState === MediaState.Stopped) {
                                messageListModel.playingAudioEventId = "";
                                messageListModel.audioPositionMs = 0;
                            }
                        }
                        onPositionChanged: {
                            messageListModel.audioPositionMs = chatAudioPlayer.position;
                        }
                        onDurationChanged: {
                            messageListModel.audioDurationMs = chatAudioPlayer.duration;
                        }
                    }
                ]
            }
        }
    ]

    Page {
        id: inboxPage
        titleBar: TitleBar {
            visibility: navigationPane.ready ? ChromeVisibility.Visible : ChromeVisibility.Hidden
            kind: TitleBarKind.FreeForm
            kindProperties: FreeFormTitleBarKindProperties {
                Container {
                    horizontalAlignment: HorizontalAlignment.Fill
                    preferredHeight: navigationPane.ready ? (beepStyle.logoColor === 0 ? ui.du(11) : ui.du(9)) : 0
                    background: Color.create(beepStyle.palette.base)
                    leftPadding: ui.du(1.5)
                    rightPadding: ui.du(1)
                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                    ImageView {
                        id: pingHeader
                        visible: navigationPane.ready
                        property bool mounted: false
                        property int countNow: roomListModel.totalUnreadCount
                        property int previousCount: 0
                        property bool looking: syncEngine.reconnecting
                        property int tapeNumber: beepStyle.logoColor
                        property bool late: false
                        function refreshNight() {
                            var h = new Date().getHours();
                            late = h >= 23 || h < 6;
                        }
                        onCreationCompleted: {
                            previousCount = countNow;
                            refreshNight();
                            mounted = true;
                        }
                        onCountNowChanged: {
                            if (mounted && beepStyle.motion && navigationPane.top === inboxPage && syncEngine.initialSyncDone && countNow > previousCount) {
                                refreshNight();
                                hop.play();
                            }
                            previousCount = countNow;
                        }
                        onLookingChanged: {
                            if (mounted && looking && beepStyle.motion) look.play();
                        }
                        onTapeNumberChanged: { if (mounted && beepStyle.motion) look.play(); }
                        animations: [
                            SequentialAnimation {
                                id: hop
                                TranslateTransition { fromY: 0; toY: -7; duration: 95 }
                                TranslateTransition { fromY: -7; toY: 0; duration: 145 }
                            },
                            SequentialAnimation {
                                id: look
                                RotateTransition { fromAngleZ: 0; toAngleZ: -11; duration: 120 }
                                RotateTransition { fromAngleZ: -11; toAngleZ: 12; duration: 210 }
                                RotateTransition { fromAngleZ: 12; toAngleZ: 0; duration: 130 }
                            }
                        ]
                        imageSource: looking || (late && hop.state !== AnimationState.Playing) ? "asset:///doze.png" : (beepStyle.logoColor === 4 ? "asset:///sky-Ping.png" : beepStyle.logoColor === 3 ? "asset:///nova-Ping.png" : (beepStyle.logoColor === 1 ? "asset:///gum-Ping.png" : (beepStyle.logoColor === 2 ? "asset:///shy-Ping.png" : "asset:///Ping.png")))
                        preferredWidth: ui.du(7)
                        preferredHeight: ui.du(7)
                        verticalAlignment: VerticalAlignment.Center
                    }
                    ImageView {
                        visible: navigationPane.ready
                        imageSource: beepStyle.logoColor === 4 ? "asset:///sky-wordmark.png" : beepStyle.logoColor === 3 ? "asset:///nova-candy.png" : (beepStyle.logoColor === 1 ? "asset:///gum.png" : (beepStyle.logoColor === 2 ? "asset:///lemon.png" : "asset:///wordmark.png"))
                        scalingMethod: ScalingMethod.AspectFit
                        preferredWidth: beepStyle.logoColor === 0 ? ui.du(26) : ui.du(25)
                        preferredHeight: beepStyle.logoColor === 0 ? ui.du(10.5) : ui.du(6)
                        verticalAlignment: VerticalAlignment.Center
                    }
                    Container { layoutProperties: StackLayoutProperties { spaceQuota: 1 } }
                    Label {
                        visible: navigationPane.ready && roomListModel.totalUnreadCount > 0
                        text: roomListModel.totalUnreadCount + " unread"
                        textStyle.base: SystemDefaults.TextStyles.SmallText
                        textStyle.color: Color.create(beepStyle.palette.accent)
                        verticalAlignment: VerticalAlignment.Center
                    }
                    ImageButton {
                        visible: navigationPane.ready
                        defaultImageSource: (beepStyle.logoColor === 4 ? "asset:///sky-menu.png" : beepStyle.logoColor === 3 ? "asset:///nova-menu.png" : (beepStyle.logoColor === 1 ? "asset:///gum-menu.png" : (beepStyle.logoColor === 2 ? "asset:///shy-menu.png" : "asset:///menu.png")))
                        preferredWidth: ui.du(8)
                        preferredHeight: ui.du(8)
                        verticalAlignment: VerticalAlignment.Center
                        onClicked: navigationPane.push(settingsPage.createObject())
                    }
                }
            }
        }
        Container {
            layout: DockLayout {}
            background: Color.create(beepStyle.palette.base)
            Container {
                visible: matrixApi.hasSavedSession && matrixApi.busy && !matrixApi.loggedIn
                background: Color.create(beepStyle.palette.base)
                layout: DockLayout {}
                horizontalAlignment: HorizontalAlignment.Fill
                verticalAlignment: VerticalAlignment.Fill
                Container {
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    layout: StackLayout {}
                    PingLoader { active: matrixApi.hasSavedSession && matrixApi.busy && !matrixApi.loggedIn }
                }
            }

            ScrollView {
                visible: !matrixApi.loggedIn && !(matrixApi.hasSavedSession && matrixApi.busy)
                horizontalAlignment: HorizontalAlignment.Fill
                verticalAlignment: VerticalAlignment.Fill
                Container {
                layout: StackLayout {}
                horizontalAlignment: HorizontalAlignment.Fill
                leftPadding: ui.du(3)
                rightPadding: ui.du(3)
                topPadding: ui.du(2)
                bottomPadding: ui.du(3)
                Container {
                    horizontalAlignment: HorizontalAlignment.Center
                    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                    ImageView {
                        imageSource: (beepStyle.logoColor === 4 ? "asset:///sky-Ping.png" : beepStyle.logoColor === 3 ? "asset:///nova-Ping.png" : (beepStyle.logoColor === 1 ? "asset:///gum-Ping.png" : (beepStyle.logoColor === 2 ? "asset:///shy-Ping.png" : "asset:///Ping.png")))
                        preferredWidth: ui.du(10)
                        preferredHeight: ui.du(10)
                    }
                    ImageView {
                        imageSource: beepStyle.logoColor === 4 ? "asset:///sky-wordmark.png" : beepStyle.logoColor === 3 ? "asset:///nova-candy.png" : (beepStyle.logoColor === 1 ? "asset:///gum.png" : (beepStyle.logoColor === 2 ? "asset:///lemon.png" : "asset:///wordmark.png"))
                        preferredWidth: ui.du(32)
                        preferredHeight: ui.du(7.5)
                        scalingMethod: ScalingMethod.AspectFit
                        verticalAlignment: VerticalAlignment.Center
                    }
                }
                Label {
                    text: "Stay in the loop."
                    horizontalAlignment: HorizontalAlignment.Center
                    textStyle.color: Color.create(beepStyle.palette.accent)
                    bottomMargin: ui.du(1.5)
                }
                DropDown {
                    id: methodDropDown
                    title: "Matrix sign-in"
                    Option { text: "Username and password"; value: "password"; selected: true }
                    Option { text: "Existing access token"; value: "token" }
                }
                TextField {
                    id: homeserverField
                    text: "https://matrix.beeper.com"
                    hintText: "https://matrix.beeper.com"
                    topMargin: ui.du(2)
                }
                TextField {
                    id: userField
                    hintText: methodDropDown.selectedValue === "token" ? "User ID (@name:server)" : "Username"
                    topMargin: ui.du(1)
                }
                TextField {
                    id: secretField
                    hintText: methodDropDown.selectedValue === "token" ? "Access token" : "Password"
                    inputMode: TextFieldInputMode.Password
                    topMargin: ui.du(1)
                }
                TextField {
                    id: recoveryKeyField
                    inputMode: TextFieldInputMode.Password
                    hintText: "Recovery key (optional)"
                    topMargin: ui.du(1)
                }
                Button {
                    id: loginButton
                    horizontalAlignment: HorizontalAlignment.Fill
                    text: matrixApi.busy ? "Logging in..." : "Log in"
                    appearance: ControlAppearance.Plain
                    color: Color.create(beepStyle.palette.button)
                    enabled: !matrixApi.busy && homeserverField.text.length > 0 && userField.text.length > 0 && secretField.text.length > 0
                    topMargin: ui.du(2)
                    onClicked: {
                        if (methodDropDown.selectedValue === "token") {
                            matrixApi.loginWithToken(homeserverField.text, userField.text, secretField.text);
                        } else {
                            matrixApi.loginWithPassword(homeserverField.text, userField.text, secretField.text);
                        }
                    }
                }
                Label {
                    text: matrixApi.lastError
                    visible: matrixApi.lastError.length > 0
                    multiline: true
                    topMargin: ui.du(1)
                    textStyle.color: Color.create("#FF999E")
                }
            }

            }
            // ---------------- Chat list ----------------
            Container {
                visible: matrixApi.loggedIn
                layout: DockLayout {}
                horizontalAlignment: HorizontalAlignment.Fill
                verticalAlignment: VerticalAlignment.Fill

                Container {
                    layout: StackLayout {}
                    horizontalAlignment: HorizontalAlignment.Fill
                    verticalAlignment: VerticalAlignment.Fill

                    Container {
                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                        horizontalAlignment: HorizontalAlignment.Fill
                        leftPadding: ui.du(1.5)
                        rightPadding: ui.du(1.5)
                        bottomMargin: ui.du(1)
                        Button {
                            visible: navigationPane.shield
                            text: "Super Shy   /   Reveal inbox"
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            onClicked: notifications.toggleShy()
                        }
                        TextField {
                            id: searchField
                            visible: !navigationPane.shield
                            hintText: "Search chats or @username"
                            property string igHandle: profileHandle(text)
                            function profileHandle(raw) {
                                var input=(raw || "").trim()
                                var match=/^@([a-z0-9_][a-z0-9_.]{0,29})$/i.exec(input)
                                if (!match) match=/^(?:https?:\/\/)?(?:www\.|m\.)?instagram\.com\/([a-z0-9_][a-z0-9_.]{0,29})\/?(?:[?#].*)?$/i.exec(input)
                                if (!match || /\.\.|\.$/.test(match[1]) || /^(p|reel|reels|explore|accounts|stories|direct|tv|about)$/i.test(match[1])) return ""
                                return match[1].toLowerCase()
                            }
                            input {
                                submitKey: SubmitKey.Search
                                onSubmitted: {
                                    if (navigationPane.shield || !searchField.text.trim()) return
                                    var first = roomListModel.submittedResult(searchField.igHandle || searchField.text)
                                    // A handle match might only be a mention. Always let the user pick.
                                    if (!searchField.igHandle && first.roomId && !first.isInvite)
                                        navigationPane.openConversation(first.roomId, first.name)
                                }
                            }
                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                            onTextChanging: roomListModel.searchQuery = profileHandle(text) || text
                        }
                    }
                    Button {
                        visible: !navigationPane.shield && searchField.igHandle.length > 0
                        horizontalAlignment: HorizontalAlignment.Fill
                        text: "Instagram  /  @" + searchField.igHandle
                        accessibility.name: "Open Instagram profile in browser"
                        onClicked: {
                            if (!navigationPane.shield && searchField.igHandle)
                                beepStyle.openInstagramProfile(searchField.igHandle)
                        }
                    }
                    Button {
                        visible: !navigationPane.shield && beepStyle.eta.length > 0
                        text: "ETA ready   /   Pick a chat or tap to clear"
                        horizontalAlignment: HorizontalAlignment.Fill
                        onClicked: beepStyle.takeEta()
                    }
                    Label {
                        visible: !navigationPane.shield && (syncEngine.reconnecting || roomListModel.invitationError.length > 0)
                        text: syncEngine.reconnecting ? "Reconnecting..." : roomListModel.invitationError
                        textStyle.color: Color.create("#ffb58a")
                        textStyle.base: SystemDefaults.TextStyles.SmallText
                    }
                    Container {
                        visible: syncEngine.initialSyncDone && roomListModel.visibleCount === 0
                        horizontalAlignment: HorizontalAlignment.Center
                        topMargin: ui.du(8)
                        ImageView {
                            imageSource: (beepStyle.logoColor === 4 ? "asset:///sky-Ping.png" : beepStyle.logoColor === 3 ? "asset:///nova-Ping.png" : (beepStyle.logoColor === 1 ? "asset:///gum-Ping.png" : (beepStyle.logoColor === 2 ? "asset:///shy-Ping.png" : "asset:///Ping.png")))
                            horizontalAlignment: HorizontalAlignment.Center
                            preferredWidth: ui.du(11)
                            preferredHeight: ui.du(11)
                        }
                        Label {
                            text: searchField.text.length ? "No matching chats" : "No visible chats"
                            horizontalAlignment: HorizontalAlignment.Center
                            textStyle.color: Color.create(beepStyle.palette.muted)
                        }
                    }
                    ListView {
                        id: roomView
                        property bool masked: navigationPane.shield
                        enabled: !masked
                        property bool prefetch: mediaManager.automatic && navigationPane.top === inboxPage
                        function inboxAvatar(uri) {
                            return uri ? media.avatar(uri, prefetch) : "";
                        }
                        property variant media: mediaManager
                        property variant alerts: notifications
                        property variant senderOptions: messageListModel
                        horizontalAlignment: HorizontalAlignment.Fill
                        property real rowWidth: ui.du(80)
                        attachedObjects: [
                            LayoutUpdateHandler {
                                onLayoutFrameChanged: {
                                    if (layoutFrame.width > 0) roomView.rowWidth = layoutFrame.width
                                }
                            }
                        ]
                        property variant controller: roomListModel
                        dataModel: roomListModel.model
                        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                        onTriggered: {
                            var item = roomListModel.roomAt(indexPath[0]);
                            if (item.roomId && !item.isInvite) {
                                navigationPane.openConversation(item.roomId, item.name);
                            }
                        }

                        listItemComponents: [
                            ListItemComponent {
                                type: ""
                                Container {
                                    id: roomRow
                                    property bool hiddenChat: !roomRow.ListItem.view || roomRow.ListItem.view.masked
                                    property string visibleName: hiddenChat ? "Super Shy" : (ListItemData.name || "Conversation")
                                    property string displayAvatar: hiddenChat ? "" : ListItemData.avatarLocalUrl || (roomRow.ListItem.view && roomRow.ListItem.initialized && ListItemData.avatarMxc ? roomRow.ListItem.view.inboxAvatar(ListItemData.avatarMxc) : "")
                                    property variant alertService: roomRow.ListItem.view ? roomRow.ListItem.view.alerts : null
                                    property bool phoneMuted: alertService && alertService.muteRevision >= 0 && ListItemData.roomId ? alertService.localMute(ListItemData.roomId) : false
                                    contextActions: [
                                        ActionSet {
                                            title: "Phone notifications"
                                            ActionItem {
                                                title: roomRow.phoneMuted ? "Remove Q10 mute" : "Mute on Q10"
                                                onTriggered: {
                                                    if (roomRow.alertService) roomRow.alertService.toggleLocalMute(ListItemData.roomId)
                                                }
                                            }
                                            ActionItem {
                                                title: "Sender LED color"
                                                enabled: !ListItemData.isInvite && !!ListItemData.roomId
                                                onTriggered: {
                                                    var list = roomRow.ListItem.view
                                                    if (list) list.senderOptions.chooseRoomLed(ListItemData.roomId)
                                                }
                                            }
                                        }
                                    ]
                                    preferredWidth: roomRow.ListItem.view ? roomRow.ListItem.view.rowWidth : ui.du(80)
                                    horizontalAlignment: HorizontalAlignment.Fill
                                    layout: StackLayout {}
                                    leftPadding: ui.du(1.5); rightPadding: ui.du(1.5); topPadding: ui.du(1.3); bottomPadding: ui.du(1.3)
                                    bottomMargin: ui.du(0.25)
                                    background: Color.create(ListItemData.isInvite ? beepStyle.palette.invite : (ListItemData.unreadCount > 0 ? beepStyle.palette.unread : beepStyle.palette.row))

                                    Container {
                                        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                        Container {
                                            preferredWidth: ui.du(9); preferredHeight: ui.du(9)
                                            verticalAlignment: VerticalAlignment.Center
                                            background: Color.create(beepStyle.palette.button)
                                            layout: DockLayout {}
                                            ProfileName {
                                                value: roomRow.hiddenChat ? "*" : (roomRow.displayAvatar ? "" : roomRow.visibleName)
                                                initial: true
                                                budget: ui.du(8)
                                                horizontalAlignment: HorizontalAlignment.Center
                                                verticalAlignment: VerticalAlignment.Center
                                            }
                                            ImageView {
                                                visible: roomRow.displayAvatar && roomRow.displayAvatar.length > 0
                                                imageSource: roomRow.displayAvatar ? roomRow.displayAvatar : ""
                                                preferredWidth: ui.du(9); preferredHeight: ui.du(9)
                                                scalingMethod: ScalingMethod.AspectFill
                                            }
                                        }
                                        Container {
                                            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                            leftMargin: ui.du(1)
                                            layout: StackLayout {}
                                            Container {
                                                horizontalAlignment: HorizontalAlignment.Fill
                                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                                // Only the emoji runs have a width cap. Let their cell take all remaining space.
                                                Container {
                                                    layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                                    clipContentToBounds: true
                                                    ProfileName {
                                                        value: roomRow.visibleName
                                                        verticalAlignment: VerticalAlignment.Center
                                                        budget: ui.du(56)
                                                    }
                                                }
                                                Container {
                                                    visible: ListItemData.unreadCount > 0
                                                    background: Color.create(beepStyle.palette.accent)
                                                    leftPadding: ui.du(0.6); rightPadding: ui.du(0.6)
                                                    Label {
                                                        text: ListItemData.unreadCount > 99 ? "99+" : (ListItemData.unreadCount > 0 ? ListItemData.unreadCount.toString() : "")
                                                        textStyle.base: SystemDefaults.TextStyles.SmallText
                                                        textStyle.color: Color.create(beepStyle.palette.base)
                                                    }
                                                }
                                            }
                                            Container {
                                                visible: !ListItemData.isInvite
                                                horizontalAlignment: HorizontalAlignment.Fill
                                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                                // Only the emoji runs have a width cap. Let their cell take all remaining space.
                                                Container {
                                                    layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                                    clipContentToBounds: true
                                                    ProfileName {
                                                        value: roomRow.hiddenChat ? "Preview hidden" : ListItemData.isTyping ? "Typing..." : (ListItemData.lastBody || "Open conversation").substring(0,128)
                                                        budget: ui.du(52)
                                                        small: true
                                                        heavy: false
                                                        ink: Color.create(ListItemData.isTyping ? beepStyle.palette.accent : beepStyle.palette.secondary)
                                                    }
                                                }
                                                Label {
                                                    text: !roomRow.hiddenChat && ListItemData.lastTs > 0 ? ListItemData.timeLabel : ""
                                                    leftMargin: ui.du(1)
                                                    textStyle.base: SystemDefaults.TextStyles.SmallText
                                                    textStyle.color: Color.create(beepStyle.palette.secondary)
                                                }
                                            }
                                            Container {
                                                visible: !roomRow.hiddenChat && ListItemData.isInvite
                                                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                                                Label {
                                                    text: "Invitation received"
                                                    layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                                                    textStyle.base: SystemDefaults.TextStyles.SmallText
                                                    textStyle.color: Color.create(beepStyle.palette.secondary)
                                                }
                                                Button {
                                                    text: "Accept"
                                                    appearance: ControlAppearance.Plain
                                                    color: Color.create(beepStyle.palette.button)
                                                    preferredWidth: ui.du(14)
                                                    onClicked: roomRow.ListItem.view.controller.acceptInvite(ListItemData.roomId)
                                                }
                                                Button {
                                                    text: "Decline"
                                                    appearance: ControlAppearance.Plain
                                                    color: Color.create("#FF999E")
                                                    preferredWidth: ui.du(14)
                                                    onClicked: roomRow.ListItem.view.controller.declineInvite(ListItemData.roomId)
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        ]
                    }
                }
            Container {
                visible: matrixApi.loggedIn && !syncEngine.initialSyncDone
                background: Color.create(beepStyle.palette.base)
                layout: DockLayout {}
                horizontalAlignment: HorizontalAlignment.Fill
                verticalAlignment: VerticalAlignment.Fill
                Container {
                    horizontalAlignment: HorizontalAlignment.Center
                    verticalAlignment: VerticalAlignment.Center
                    layout: StackLayout {}
                    PingLoader { active: matrixApi.loggedIn && !syncEngine.initialSyncDone; reconnecting: syncEngine.reconnecting }
                }
            }

                VerificationOverlay {}
            }
        }
    }
}
