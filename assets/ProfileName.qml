import bb.cascades 1.4
import "emojimap.js" as Art

// The system typeface handles names. Emoji use PNGs, like reaction icons.
// Plain names use only the first Label. Recycle additional runs with the row.
Container {
    id: line
    property string value: ""
    property bool initial: false
    property bool small: false
    property bool heavy: true
    property variant ink: Color.White
    property real budget: ui.du(52)
    property bool mounted: false
    property real iconSide: ui.du(initial ? 4.6 : small ? 2.8 : 3.4)
    implicitLayoutAnimationsEnabled: false
    layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
    maxWidth: budget

    function redraw() {
        if (!mounted) return
        var runs=Art.profileParts(value,initial)
        // Limit native components created by a single remote display name.
        if (runs.length>17) runs=runs.slice(0,16).concat([{text:"..."}])
        var icons=0,letters=0
        for(var i=0;i<runs.length;++i) {
            if(runs[i].asset) ++icons
            else letters+=runs[i].text.length
        }
        var available=budget-icons*iconSide
        var used=0
        for(var j=0;j<runs.length;++j) {
            var r=runs[j]
            var image=!!r.asset
            var part=used<line.count()?line.at(used):null
            if(part && part.picture!==image) {
                line.remove(part)
                part.destroy()
                part=null
            }
            if(!part) {
                part=image?iconDef.createObject():wordDef.createObject()
                if(!part) break
                line.insert(used,part)
            }
            if(image) part.imageSource=r.asset
            else {
                part.text=r.text
                part.maxWidth=Math.max(1,Math.floor(available*r.text.length/Math.max(1,letters)))
            }
            ++used
        }
        while(line.count()>used) {
            var old=line.at(line.count()-1)
            line.remove(old)
            old.destroy()
        }
    }
    onCreationCompleted: { mounted=true; redraw() }
    onValueChanged: redraw()
    onBudgetChanged: redraw()
    onIconSideChanged: redraw()
    attachedObjects: [
        ComponentDefinition {
            id: wordDef
            Label {
                property bool picture: false
                textFormat: TextFormat.Plain
                multiline: false
                verticalAlignment: VerticalAlignment.Center
                textStyle.fontSize: line.small ? FontSize.Small : FontSize.Medium
                textStyle.fontWeight: line.heavy ? FontWeight.Bold : FontWeight.Normal
                textStyle.color: line.ink
                leftMargin: 0
                rightMargin: 0
            }
        },
        ComponentDefinition {
            id: iconDef
            ImageView {
                property bool picture: true
                verticalAlignment: VerticalAlignment.Center
                scalingMethod: ScalingMethod.AspectFit
                loadEffect: ImageViewLoadEffect.None
                preferredWidth: line.iconSide
                preferredHeight: line.iconSide
                leftMargin: 0
                rightMargin: 0
            }
        }
    ]
}
