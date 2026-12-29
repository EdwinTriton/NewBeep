import bb.cascades 1.4
import bb.multimedia 1.0

Container {
    id: deck
    background: Color.create(beepStyle.palette.panel)
    topPadding: ui.du(1.5)
    bottomPadding: ui.du(1.5)
    leftPadding: ui.du(1)
    rightPadding: ui.du(1)
    function listen(url) {
        sample.stop();
        sample.sourceUrl = url;
        sample.play();
    }
    function turn(forward) {
        sample.stop();
        if (forward) beepStyle.nextLogoColor();
        else beepStyle.previousTape();
        if (beepStyle.motion) {
            leftSpin.stop(); rightSpin.stop();
            leftSpin.play(); rightSpin.play();
        }
        if (clicks.checked) listen(beepStyle.previewTone(true).replace("NewBeep.wav", "NewBeep-Click.wav"));
    }
    attachedObjects: [ MediaPlayer { id: sample } ]
    Container {
        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
        horizontalAlignment: HorizontalAlignment.Fill
        Container {
            layout: DockLayout {}
            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
            verticalAlignment: VerticalAlignment.Center
            ImageButton {
                defaultImageSource: "asset:///prev.png"
                preferredWidth: ui.du(10)
                preferredHeight: ui.du(10)
                horizontalAlignment: HorizontalAlignment.Center
                onClicked: deck.turn(false)
            }
        }
        Container {
            layout: DockLayout {}
            preferredWidth: ui.du(32)
            preferredHeight: ui.du(20)
            ImageView {
                imageSource: (beepStyle.logoColor === 4 ? "asset:///sky-cassette.png" : beepStyle.logoColor === 3 ? "asset:///nova-cassette.png" : (beepStyle.logoColor === 1 ? "asset:///gum-cassette.png" : (beepStyle.logoColor === 2 ? "asset:///shy-cassette.png" : "asset:///cassette.png")))
                preferredWidth: ui.du(32)
                preferredHeight: ui.du(20)
                scalingMethod: ScalingMethod.AspectFit
            }
            ImageView {
                imageSource: "asset:///spool.png"
                preferredWidth: ui.du(5)
                preferredHeight: ui.du(5)
                horizontalAlignment: HorizontalAlignment.Center
                verticalAlignment: VerticalAlignment.Center
                translationX: ui.du(7.44) * -1
                translationY: -ui.du(0.69)
                animations: [ RotateTransition { id: leftSpin; fromAngleZ: 0; toAngleZ: 720; duration: 920 } ]
            }
            ImageView {
                imageSource: "asset:///spool.png"
                preferredWidth: ui.du(5)
                preferredHeight: ui.du(5)
                horizontalAlignment: HorizontalAlignment.Center
                verticalAlignment: VerticalAlignment.Center
                translationX: ui.du(7.44) * 1
                translationY: -ui.du(0.69)
                animations: [ RotateTransition { id: rightSpin; fromAngleZ: 0; toAngleZ: 720; duration: 920 } ]
            }
            gestureHandlers: [ TapHandler { onTapped: deck.turn(true) } ]
        }
        Container {
            layout: DockLayout {}
            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
            verticalAlignment: VerticalAlignment.Center
            ImageButton {
                defaultImageSource: "asset:///next.png"
                preferredWidth: ui.du(10)
                preferredHeight: ui.du(10)
                horizontalAlignment: HorizontalAlignment.Center
                onClicked: deck.turn(true)
            }
        }
    }
    Container {
        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
        horizontalAlignment: HorizontalAlignment.Fill
        background: Color.create(beepStyle.palette.base)
        topMargin: ui.du(1.5)
        topPadding: ui.du(1.3)
        bottomPadding: ui.du(1.3)
        leftPadding: ui.du(1.5)
        rightPadding: ui.du(1.5)
        Label {
            text: beepStyle.palette.tape + "   " + beepStyle.palette.name
            textStyle.fontFamily: "Monospace"
            textStyle.base: SystemDefaults.TextStyles.SmallText
            textStyle.color: Color.create(beepStyle.palette.accent)
            verticalAlignment: VerticalAlignment.Center
            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
        }
        ImageView {
            imageSource: beepStyle.logoColor === 4 ? "asset:///sky-wordmark.png" : beepStyle.logoColor === 3 ? "asset:///nova-candy.png" : (beepStyle.logoColor === 1 ? "asset:///gum.png" : (beepStyle.logoColor === 2 ? "asset:///lemon.png" : "asset:///wordmark.png"))
            preferredWidth: ui.du(22)
            preferredHeight: ui.du(5.3)
            scalingMethod: ScalingMethod.AspectFit
            verticalAlignment: VerticalAlignment.Center
        }
    }
    Container {
        layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
        horizontalAlignment: HorizontalAlignment.Fill
        Button {
            text: "Hear tape"
            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
            onClicked: deck.listen(beepStyle.previewTone(false))
        }
        Button {
            text: "Hear original"
            layoutProperties: StackLayoutProperties { spaceQuota: 1 }
            onClicked: deck.listen(beepStyle.previewTone(true))
        }
    }
    CheckBox {
        id: clicks
        text: "Cassette click"
        checked: notifications.preference("click")
        onCheckedChanged: notifications.setPreference("click", checked)
    }
}
