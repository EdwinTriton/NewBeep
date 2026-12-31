import bb.cascades 1.4

// One sweep is one minute of tape. The counter continues across sweeps.
Container {
    id: tape
    signal cancelRequested()
    signal sendRequested()
    property bool canSend: false
    property int elapsedMs: 0
    property int seconds: Math.floor(elapsedMs / 1000)
    function stamp(s) {
        var m = Math.floor(s / 60)
        return (m < 10 ? "0" : "") + m + ":" + (s % 60 < 10 ? "0" : "") + (s % 60)
    }
    function sweep(ms) {
        return (ms % 60000) / 60000
    }
    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
    implicitLayoutAnimationsEnabled: false
    preferredHeight: ui.du(7)
    minHeight: ui.du(7)
    maxHeight: ui.du(7)
    verticalAlignment: VerticalAlignment.Center
    // Keep discard at the opposite end from the send button.
    Container {
        id: eject
        preferredWidth: ui.du(12)
        preferredHeight: ui.du(7)
        layout: DockLayout {}
        accessibility.name: "Cancel and discard voice recording"
        gestureHandlers: [ TapHandler { onTapped: tape.cancelRequested() } ]
        ImageView {
            imageSource: "asset:///stop.png"
            // The stop artwork occupies only 70 of its 128 pixels.
            // Scale the image inside the unchanged 12 x 7 touch target.
            preferredWidth: ui.du(7)
            scaleX: 1.4
            scaleY: 1.4
            preferredHeight: ui.du(7)
            horizontalAlignment: HorizontalAlignment.Center
            verticalAlignment: VerticalAlignment.Center
            touchPropagationMode: TouchPropagationMode.None
            scalingMethod: ScalingMethod.AspectFit
        }
    }
    Container {
        layoutProperties: StackLayoutProperties { spaceQuota: 1 }
        leftPadding: ui.du(1)
        rightPadding: ui.du(1)
        verticalAlignment: VerticalAlignment.Center
        Container {
            layout: DockLayout {}
            horizontalAlignment: HorizontalAlignment.Fill
            preferredHeight: ui.du(4.5)
            maxHeight: ui.du(4.5)
            clipContentToBounds: true
            Label {
                horizontalAlignment: HorizontalAlignment.Center
                text: "REC  " + tape.stamp(tape.seconds)
                textStyle.base: SystemDefaults.TextStyles.SmallText
                textStyle.color: Color.create(beepStyle.palette.accent)
                textStyle.fontWeight: FontWeight.Bold
                verticalAlignment: VerticalAlignment.Center
            }
        }
        Container {
            id: rail
            property real span: 0
            property real ratio: tape.sweep(tape.elapsedMs)
            layout: DockLayout {}
            horizontalAlignment: HorizontalAlignment.Fill
            preferredHeight: ui.du(2)
            implicitLayoutAnimationsEnabled: false
            attachedObjects: [
                LayoutUpdateHandler {
                    onLayoutFrameChanged: rail.span = layoutFrame.width
                }
            ]
            Container {
                background: Color.create(beepStyle.palette.incoming)
                horizontalAlignment: HorizontalAlignment.Fill
                verticalAlignment: VerticalAlignment.Center
                preferredHeight: ui.du(0.7)
            }
            Container {
                background: Color.create(beepStyle.palette.accent)
                verticalAlignment: VerticalAlignment.Center
                preferredWidth: Math.round(rail.span * rail.ratio)
                preferredHeight: ui.du(0.7)
                implicitLayoutAnimationsEnabled: false
            }
            ImageView {
                imageSource: "asset:///spark.png"
                preferredWidth: ui.du(2)
                preferredHeight: ui.du(2)
                translationX: Math.round(Math.max(0,rail.span - ui.du(2)) * rail.ratio)
                verticalAlignment: VerticalAlignment.Center
            }
        }
    }
    Container {
        id: sendTape
        enabled: tape.canSend
        opacity: tape.canSend ? 1 : 0.5
        preferredWidth: ui.du(12)
        preferredHeight: ui.du(7)
        layout: DockLayout {}
        accessibility.name: "Send voice message"
        gestureHandlers: [ TapHandler { onTapped: { if (tape.canSend) tape.sendRequested() } } ]
        ImageView {
            imageSource: "asset:///" + (["", "gum-", "shy-", "nova-", "sky-"][beepStyle.logoColor] || "") + "cassette.png"
            preferredWidth: ui.du(9.6)
            preferredHeight: ui.du(6)
            horizontalAlignment: HorizontalAlignment.Center
            verticalAlignment: VerticalAlignment.Center
            touchPropagationMode: TouchPropagationMode.None
            scalingMethod: ScalingMethod.AspectFit
        }
    }
}
