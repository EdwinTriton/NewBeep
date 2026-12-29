import bb.cascades 1.4
import "emojimap.js" as Art
Container {
    id: tile
    property string symbol: ""
    property bool tab: false
    property bool active: false
    signal picked()
    layoutProperties: StackLayoutProperties { spaceQuota: 1 }
    layout: DockLayout {}
    preferredHeight: ui.du(tab ? 7.5 : 9.25)
    background: active ? Color.create(beepStyle.palette.accent) : (tab ? Color.create(beepStyle.palette.panel) : Color.Transparent)
    gestureHandlers: [ TapHandler { onTapped: { if (tile.symbol) tile.picked() } } ]
    ImageView {
        horizontalAlignment: HorizontalAlignment.Center
        verticalAlignment: VerticalAlignment.Center
        imageSource: Art.emojiAsset(tile.symbol)
        loadEffect: ImageViewLoadEffect.None
        preferredWidth: ui.du(tile.tab ? 4.7 : 6)
        preferredHeight: ui.du(tile.tab ? 4.7 : 6)
        scalingMethod: ScalingMethod.AspectFit
    }
}
