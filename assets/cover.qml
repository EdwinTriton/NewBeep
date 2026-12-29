import bb.cascades 1.4

Container {
    background: Color.create(beepStyle.palette.base)
    horizontalAlignment: HorizontalAlignment.Fill
    verticalAlignment: VerticalAlignment.Fill
    layout: DockLayout {}
    Container {
        horizontalAlignment: HorizontalAlignment.Center
        verticalAlignment: VerticalAlignment.Center
        ImageView {
            horizontalAlignment: HorizontalAlignment.Center
            imageSource: beepStyle.logoColor === 4 ? "asset:///sky-oval.png" : beepStyle.logoColor === 3 ? "asset:///nova-oval.png" : (beepStyle.logoColor === 1 ? "asset:///gum-oval.png" : (beepStyle.logoColor === 2 ? "asset:///shy-oval.png" : "asset:///oval.png"))
            preferredWidth: ui.du(31)
            preferredHeight: ui.du(18.17)
            scalingMethod: ScalingMethod.AspectFit
            bottomMargin: 0
        }
        Label {
            topMargin: 0
            text: roomListModel.totalUnreadCount > 0 ? roomListModel.totalUnreadCount + " unread" : "Stay in the loop."
            horizontalAlignment: HorizontalAlignment.Center
            textStyle.base: SystemDefaults.TextStyles.SmallText
            textStyle.color: Color.create(beepStyle.palette.accent)
        }
    }
}
