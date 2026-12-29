import bb.cascades 1.4
Page {
    Container {
        layout: DockLayout {}
        horizontalAlignment: HorizontalAlignment.Fill
        verticalAlignment: VerticalAlignment.Fill
        background: Color.create(beepStyle.palette.base)
        attachedObjects: [
            LayoutUpdateHandler {
                onLayoutFrameChanged: {
                    if (layoutFrame.width > 0 && layoutFrame.height > 0) beepStyle.firstLayout()
                }
            }
        ]
        PingLoader {
            verticalAlignment: VerticalAlignment.Center
            active: true
        }
    }
}
