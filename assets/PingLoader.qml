import bb.cascades 1.4

Container {
    id: ping
    property bool active: false
    horizontalAlignment: HorizontalAlignment.Center
    property bool reconnecting: false
    layout: StackLayout {}
    implicitLayoutAnimationsEnabled: false
    preferredWidth: ui.du(74)
    maxWidth: ui.du(74)
    Container {
        horizontalAlignment: HorizontalAlignment.Center
        layout: DockLayout {}
        ImageView {
            imageSource: (beepStyle.logoColor === 4 ? "asset:///sky-stage.png" : beepStyle.logoColor === 3 ? "asset:///nova-stage.png" : (beepStyle.logoColor === 1 ? "asset:///gum-stage.png" : (beepStyle.logoColor === 2 ? "asset:///shy-stage.png" : "asset:///stage.png")))
            preferredWidth: ui.du(32)
            preferredHeight: ui.du(32)
        }
        ImageView {
            imageSource: (beepStyle.logoColor === 4 ? "asset:///sky-ears.png" : beepStyle.logoColor === 3 ? "asset:///nova-ears.png" : (beepStyle.logoColor === 1 ? "asset:///gum-ears.png" : (beepStyle.logoColor === 2 ? "asset:///shy-ears.png" : "asset:///ears.png")))
            preferredWidth: ui.du(32)
            preferredHeight: ui.du(32)
            id: earLight
            opacity: 0
            animations: [
                SequentialAnimation {
                    id: blink
                    repeatCount: AnimationRepeatCount.Forever
                    FadeTransition { fromOpacity: 0; toOpacity: 1; duration: 320 }
                    FadeTransition { fromOpacity: 1; toOpacity: 0; duration: 540 }
                }
            ]
        }
    }
    // Reserve the same caption space on both scenes, even for wrapped lines.
    Container {
        horizontalAlignment: HorizontalAlignment.Fill
        layout: DockLayout {}
        minHeight: ui.du(11)
        preferredHeight: ui.du(11)
        Label {
            text: beepStyle.palette.loadingLine
            textFormat: TextFormat.Plain
            horizontalAlignment: HorizontalAlignment.Fill
            verticalAlignment: VerticalAlignment.Center
            multiline: true
            textStyle.textAlign: TextAlign.Center
            textStyle.base: pocket.style
            textStyle.fontSize: FontSize.Medium
            textStyle.color: Color.create(beepStyle.palette.accent)
        }
    }
    Container {
        layout: DockLayout {}
        horizontalAlignment: HorizontalAlignment.Center
        visible: ping.reconnecting
        preferredHeight: ui.du(5)
        Label {
            visible: ping.reconnecting
            text: "Waiting for a connection..."
            verticalAlignment: VerticalAlignment.Center
            textStyle.fontSize: FontSize.XSmall
            textStyle.color: Color.create(beepStyle.palette.secondary)
        }
    }
    property bool laidOut: false
    attachedObjects: [
        TextStyleDefinition {
            id: pocket
            fontFamily: "Ping Pocket, sans-serif"
            rules: FontFaceRule {
                source: "asset:///PingPocket.ttf"
                fontFamily: "Ping Pocket"
            }
        },
        LayoutUpdateHandler {
            onLayoutFrameChanged: {
                ping.laidOut = layoutFrame.width > 0 && layoutFrame.height > 0
            }
        }
    ]
    property bool animating: laidOut && active && beepStyle.motion
    onAnimatingChanged: {
        if (animating) blink.play();
        else { blink.stop(); earLight.opacity = 0; }
    }
}
