import bb.cascades 1.4
import "emojimap.js" as Art

Container {
    id: body
    property string value: ""
    property real budget: ui.du(54)
    property variant ink: Color.White
    property bool deleted: false
    property bool ready: false
    maxWidth: budget
    visible: value.length > 0
    implicitLayoutAnimationsEnabled: false
    function render() {
        if (!ready) return
        var rows=Art.bubbleRows(value)
        plain.text=rows.length ? "" : value
        var used=1
        for(var i=0;i<rows.length;++i){
            var row=used<body.count()?body.at(used):null
            if (!row) { row=rowDef.createObject(); body.add(row) }
            used++
            var parts=rows[i], pictures=0, letters=0
            for(var k=0;k<parts.length;++k){
                if(parts[k].asset) pictures++
                else letters+=parts[k].text.length
            }
            for(var j=0;j<parts.length;++j){
                var r=parts[j], picture=!!r.asset
                var item=j<row.count()?row.at(j):null
                if(item && item.picture!==picture){
                    row.remove(item); item.destroy(); item=null
                }
                if(!item){
                    item=picture?iconDef.createObject():textDef.createObject()
                    row.insert(j,item)
                }
                if(picture) item.imageSource=r.asset
                else {
                    item.maxWidth=Math.max(1,Math.floor((budget-pictures*ui.du(3.6))*r.text.length/letters))
                    item.text=r.text
                }
            }
            trim(row,parts.length)
        }
        trim(body,used)
    }
    function trim(parentRow,keep) {
        while(parentRow.count()>keep){
            var old=parentRow.at(parentRow.count()-1)
            parentRow.remove(old); old.destroy()
        }
    }
    onCreationCompleted: { ready=true; render() }
    onValueChanged: render()
    onBudgetChanged: render()
    Label {
        id: plain
        visible: text.length>0
        multiline: true
        maxWidth: body.budget
        preferredWidth: text.length>32 || text.indexOf("\n")>=0 ? body.budget : -1
        textFormat: TextFormat.Plain
        content.flags: TextContentFlag.ActiveText
        textStyle.color: body.ink
        textStyle.fontStyle: body.deleted ? FontStyle.Italic : FontStyle.Default
        implicitLayoutAnimationsEnabled: false
    }
    attachedObjects: [
        ComponentDefinition {
            id: rowDef
            Container {
                layout: StackLayout { orientation: LayoutOrientation.LeftToRight }
                implicitLayoutAnimationsEnabled: false
                topMargin: 0
                bottomMargin: 0
            }
        },
        ComponentDefinition {
            id: iconDef
            ImageView {
                property bool picture: true
                preferredWidth: ui.du(3.6)
                preferredHeight: ui.du(3.6)
                scalingMethod: ScalingMethod.AspectFit
                loadEffect: ImageViewLoadEffect.None
                verticalAlignment: VerticalAlignment.Center
                leftMargin: 0
                rightMargin: 0
            }
        },
        ComponentDefinition {
            id: textDef
            Label {
                property bool picture: false
                multiline: true
                textFormat: TextFormat.Plain
                content.flags: TextContentFlag.ActiveText
                verticalAlignment: VerticalAlignment.Center
                textStyle.color: body.ink
                leftMargin: 0
                rightMargin: 0
            }
        }
    ]
}
