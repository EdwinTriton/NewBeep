import bb.cascades 1.4
import "emojimap.js" as Art

Page {
    id: deck
    property string mode: ""
    property string room: ""
    property string target: ""
    property variant origin
    property variant recent: []
    property int group: Art.sectionAt(sheet)
    property int sheet: 0
    property int pages: Art.starts[8]
    signal chosen(string symbol)
    signal dismissed()
    function getKey(n) { return Art.pageSymbol(sheet,n) }
    function select(n) { var k=getKey(n); if(k) chosen(k) }
    function category(n) { sheet=Art.starts[n] }
    Container {
        background: Color.create(beepStyle.palette.base)
        horizontalAlignment: HorizontalAlignment.Fill
        verticalAlignment: VerticalAlignment.Fill
        topPadding: ui.du(1)
        Container {
            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
            horizontalAlignment: HorizontalAlignment.Fill
            leftPadding: ui.du(2)
            Label {
                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                verticalAlignment: VerticalAlignment.Center
                text: deck.mode==="default" ? "Double-tap reaction" : deck.mode==="react" ? "React with..." : "Insert emoji"
                textStyle.fontWeight: FontWeight.Bold
                textStyle.color: Color.create(beepStyle.palette.accent)
            }
            Button { text: "Cancel"; preferredWidth: ui.du(21); onClicked: deck.dismissed() }
        }
        Container {
            visible: deck.recent.length > 0
            horizontalAlignment: HorizontalAlignment.Fill
            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
            background: Color.create(beepStyle.palette.panel)
            ImageView {
                imageSource: "asset:///emoji/1f552.png"
                accessibility.name: "Recent emojis"
                verticalAlignment: VerticalAlignment.Center
                preferredWidth: ui.du(3.4)
                preferredHeight: ui.du(3.4)
                leftMargin: ui.du(1)
                rightMargin: ui.du(1)
            }
            EmojiTile { tab: true; symbol: deck.recent[0] || ""; onPicked: deck.chosen(symbol) }
            EmojiTile { tab: true; symbol: deck.recent[1] || ""; onPicked: deck.chosen(symbol) }
            EmojiTile { tab: true; symbol: deck.recent[2] || ""; onPicked: deck.chosen(symbol) }
            EmojiTile { tab: true; symbol: deck.recent[3] || ""; onPicked: deck.chosen(symbol) }
            EmojiTile { tab: true; symbol: deck.recent[4] || ""; onPicked: deck.chosen(symbol) }
            EmojiTile { tab: true; symbol: deck.recent[5] || ""; onPicked: deck.chosen(symbol) }
            EmojiTile { tab: true; symbol: deck.recent[6] || ""; onPicked: deck.chosen(symbol) }
            EmojiTile { tab: true; symbol: deck.recent[7] || ""; onPicked: deck.chosen(symbol) }
        }
        Container {
            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
            horizontalAlignment: HorizontalAlignment.Fill
            implicitLayoutAnimationsEnabled: false
            EmojiTile { tab: true; active: deck.group === 0; symbol: Art.tabs[0]; onPicked: deck.category(0) }
            EmojiTile { tab: true; active: deck.group === 1; symbol: Art.tabs[1]; onPicked: deck.category(1) }
            EmojiTile { tab: true; active: deck.group === 2; symbol: Art.tabs[2]; onPicked: deck.category(2) }
            EmojiTile { tab: true; active: deck.group === 3; symbol: Art.tabs[3]; onPicked: deck.category(3) }
            EmojiTile { tab: true; active: deck.group === 4; symbol: Art.tabs[4]; onPicked: deck.category(4) }
            EmojiTile { tab: true; active: deck.group === 5; symbol: Art.tabs[5]; onPicked: deck.category(5) }
            EmojiTile { tab: true; active: deck.group === 6; symbol: Art.tabs[6]; onPicked: deck.category(6) }
            EmojiTile { tab: true; active: deck.group === 7; symbol: Art.tabs[7]; onPicked: deck.category(7) }
        }
        Container {
            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
            horizontalAlignment: HorizontalAlignment.Fill
            implicitLayoutAnimationsEnabled: false
            EmojiTile { symbol: deck.getKey(0); onPicked: deck.select(0) }
            EmojiTile { symbol: deck.getKey(1); onPicked: deck.select(1) }
            EmojiTile { symbol: deck.getKey(2); onPicked: deck.select(2) }
            EmojiTile { symbol: deck.getKey(3); onPicked: deck.select(3) }
            EmojiTile { symbol: deck.getKey(4); onPicked: deck.select(4) }
            EmojiTile { symbol: deck.getKey(5); onPicked: deck.select(5) }
            EmojiTile { symbol: deck.getKey(6); onPicked: deck.select(6) }
            EmojiTile { symbol: deck.getKey(7); onPicked: deck.select(7) }
        }
        Container {
            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
            horizontalAlignment: HorizontalAlignment.Fill
            implicitLayoutAnimationsEnabled: false
            EmojiTile { symbol: deck.getKey(8); onPicked: deck.select(8) }
            EmojiTile { symbol: deck.getKey(9); onPicked: deck.select(9) }
            EmojiTile { symbol: deck.getKey(10); onPicked: deck.select(10) }
            EmojiTile { symbol: deck.getKey(11); onPicked: deck.select(11) }
            EmojiTile { symbol: deck.getKey(12); onPicked: deck.select(12) }
            EmojiTile { symbol: deck.getKey(13); onPicked: deck.select(13) }
            EmojiTile { symbol: deck.getKey(14); onPicked: deck.select(14) }
            EmojiTile { symbol: deck.getKey(15); onPicked: deck.select(15) }
        }
        Container {
            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
            horizontalAlignment: HorizontalAlignment.Fill
            implicitLayoutAnimationsEnabled: false
            EmojiTile { symbol: deck.getKey(16); onPicked: deck.select(16) }
            EmojiTile { symbol: deck.getKey(17); onPicked: deck.select(17) }
            EmojiTile { symbol: deck.getKey(18); onPicked: deck.select(18) }
            EmojiTile { symbol: deck.getKey(19); onPicked: deck.select(19) }
            EmojiTile { symbol: deck.getKey(20); onPicked: deck.select(20) }
            EmojiTile { symbol: deck.getKey(21); onPicked: deck.select(21) }
            EmojiTile { symbol: deck.getKey(22); onPicked: deck.select(22) }
            EmojiTile { symbol: deck.getKey(23); onPicked: deck.select(23) }
        }
        Container {
            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
            horizontalAlignment: HorizontalAlignment.Fill
            implicitLayoutAnimationsEnabled: false
            EmojiTile { symbol: deck.getKey(24); onPicked: deck.select(24) }
            EmojiTile { symbol: deck.getKey(25); onPicked: deck.select(25) }
            EmojiTile { symbol: deck.getKey(26); onPicked: deck.select(26) }
            EmojiTile { symbol: deck.getKey(27); onPicked: deck.select(27) }
            EmojiTile { symbol: deck.getKey(28); onPicked: deck.select(28) }
            EmojiTile { symbol: deck.getKey(29); onPicked: deck.select(29) }
            EmojiTile { symbol: deck.getKey(30); onPicked: deck.select(30) }
            EmojiTile { symbol: deck.getKey(31); onPicked: deck.select(31) }
        }
        Container {
            layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
            horizontalAlignment: HorizontalAlignment.Fill
            Button { text: "Prev"; preferredWidth: ui.du(19); onClicked: deck.sheet=(deck.sheet+deck.pages-1)%deck.pages }
            Label {
                layoutProperties: StackLayoutProperties { spaceQuota: 1 }
                verticalAlignment: VerticalAlignment.Center
                text: Art.titles[deck.group]+"  "+(deck.sheet+1)+"/"+deck.pages
                textStyle.base: SystemDefaults.TextStyles.SmallText
                textStyle.color: Color.create(beepStyle.palette.text)
            }
            Button { text: "Next"; preferredWidth: ui.du(19); onClicked: deck.sheet=(deck.sheet+1)%deck.pages }
        }
    }
}
