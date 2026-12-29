function indexOfKey(key) {
    return Object.prototype.hasOwnProperty.call(keys,key) ? keys[key] : -1
}
function emojiAsset(key) {
    if (!key || key.length > 40) return ""
    var i = indexOfKey(key.replace(/\ufe0f/g,""))
    return i < 0 ? "" : "asset:///emoji/" + files[i]
}
// Display only. Keep the wire, drafts, edits and copied message Unicode intact.
// Longest supported chain wins, including modifiers, regional pairs and ZWJ.
// Never hand private font codes to profile labels. Preserve original
// text runs and render each recognized sequence as a separate PNG.
function profileParts(text, initial) {
    var runs=[]
    if (!text) return runs
    display(text,runs)
    if (!runs.length) runs.push({text:text})
    if (initial) {
        if (runs[0].asset) return [runs[0]]
        var s=runs[0].text
        var size=/^[\ud800-\udbff][\udc00-\udfff]/.test(s)?2:1
        while (size<s.length && /[\u0300-\u036f]/.test(s.charAt(size)))++size
        return [{text:s.substring(0,size).toUpperCase()}]
    }
    return runs
}
function display(text,runs) {
    if (!text || !/[\ud800-\udbff\u200d\u20e3\ufe0f\u2300-\u2bff]/.test(text)) return text || ""
    var result="", start=0, size=text.length
    for (var i=0; i<size; ++i) {
        var c=text.charCodeAt(i)
        if(c<0x2000 && text.charCodeAt(i+1)!==0xfe0f && text.charCodeAt(i+1)!==0x20e3) continue
        if(c>=0xdc00 && c<=0xdfff) continue
        var key="", best=-1, end=i
        for(var j=i; j<size && j<i+32; ++j) {
            var u=text.charCodeAt(j)
            if(j>i && u<0x2000) break
            if(u===0xfe0f){ if(end===j) end++; continue }
            key+=text.charAt(j)
            if(u>=0xd800 && u<=0xdbff) continue
            var k=indexOfKey(key)
            if(k>=0){ best=k;end=j+1 }
            if(j+1>=size) break
            var next=text.charCodeAt(j+1)
            if(next!==0xfe0f && next!==0x200d && next!==0x20e3 && u!==0x200d &&
               next!==0xd83c && next!==0xdb40) break
        }
        if(best>=0){
            if (runs) {
                if (start<i) runs.push({text:text.substring(start,i)})
                runs.push({asset:"asset:///emoji/"+files[best],end:end})
            } else result+=text.substring(start,i)+String.fromCharCode(0xe800+best)
            start=end;i=end-1
        }
    }
    if (runs && start<size) runs.push({text:text.substring(start)})
    return result+text.substring(start)
}
var tabs=["\ud83d\udc30", "\ud83d\ude02", "\ud83d\udc4b", "\ud83d\udc31", "\ud83c\udf53", "\ud83c\udfa7", "\ud83c\udfd9\ufe0f", "\ud83c\udfc1"]
var quick=["\ud83d\udc30", "\u2764\ufe0f", "\ud83d\ude02", "\ud83d\ude2d", "\ud83e\udd79", "\ud83d\ude0d", "\ud83e\udd70", "\ud83e\udef6", "\ud83d\udc4d", "\ud83d\udc4e", "\ud83d\udd25", "\ud83d\udc80", "\ud83e\udd23", "\ud83d\ude05", "\ud83e\udd72", "\ud83e\udee0", "\ud83d\ude18", "\ud83d\ude0e", "\ud83d\ude33", "\ud83e\udee1", "\ud83e\udd7a", "\ud83d\ude4f", "\ud83d\udc40", "\ud83e\udd0d", "\ud83d\udc99", "\ud83d\udc9a", "\ud83e\ude77", "\u2728", "\ud83c\udf89", "\ud83d\udcaf", "\ud83e\udd14", "\ud83d\ude2e", "\ud83d\ude42", "\ud83d\ude01", "\ud83d\ude06", "\ud83d\ude07", "\ud83d\ude0f", "\ud83d\ude0c", "\ud83d\ude43", "\ud83e\udd2d", "\ud83e\udee2", "\ud83e\udee3", "\ud83d\ude2c", "\ud83d\ude11", "\ud83d\ude44", "\ud83d\ude22", "\ud83d\udc94", "\ud83d\ude21", "\ud83e\udd73", "\ud83d\ude34", "\ud83e\udd1d", "\ud83e\udd1e", "\ud83d\udc4f", "\ud83d\udc4c", "\ud83d\udcaa", "\u270c\ufe0f", "\ud83e\udec2", "\ud83d\udc07", "\ud83e\udd8b", "\ud83c\udf38", "\ud83c\udf40", "\u2b50", "\ud83c\udfb5", "\ud83d\udc8c"]
function expandedReactions(rows) {
    if(!rows || rows.length<=6)return ""
    var parts=[]
    for(var i=0;i<rows.length;++i) {
        if(rows[i].key)parts.push(display(rows[i].key)+"\u00a0"+rows[i].count)
    }
    return parts.join("   ")
}
quick=quick.concat(["\ud83d\udc3e", "\ud83e\udee9", "\ud83e\udee8", "\ud83e\udd75", "\ud83e\udd76", "\ud83e\udee5", "\ud83e\udee4", "\ud83e\udd78", "\ud83e\udef0", "\ud83e\udef5", "\ud83e\udef7", "\ud83e\udef8", "\ud83e\udef1", "\ud83e\udef2", "\ud83e\udef3", "\ud83e\udef4", "\ud83e\udef6\ud83c\udffd", "\ud83e\udec0", "\ud83e\udde0", "\ud83e\udee7", "\ud83e\udea9", "\ud83e\udebc", "\ud83e\udebb", "\ud83e\udeb7", "\ud83e\udebd", "\ud83e\udece", "\ud83e\udecf", "\ud83e\udebf", "\ud83e\uded0", "\ud83e\udd40", "\ud83c\udf52", "\ud83c\udf80"])

var titles=["Favorites","Faces","People","Nature","Food","Play","Places","Symbols"]
var groups=null
function collection(group){
    if(group===0)return quick
    if(!groups){
        groups=[quick,[],[],[],[],[],[],[]]
        for(var key in keys){
            if(!Object.prototype.hasOwnProperty.call(keys,key))continue
            var c=parseInt(files[keys[key]],16)
            var g=(c>=0x1f1e6&&c<=0x1f1ff)||c===0x1f3f3||c===0x1f3f4 ? 7 :
                (c>=0x1f600&&c<=0x1f64f)||(c>=0x1f910&&c<=0x1f92f)||(c>=0x1f970&&c<=0x1f97f)||(c>=0x1fae0&&c<=0x1faef)||(c>=0x1f493&&c<=0x1f49f) ? 1 :
                (c>=0x1f440&&c<=0x1f492)||(c>=0x1f9b0&&c<=0x1f9df)||(c>=0x1faf0&&c<=0x1faff)||(c>=0x1f930&&c<=0x1f93f)||key.indexOf("\ud83c\udffb")>=0 ? 2 :
                (c>=0x1f400&&c<=0x1f43f)||(c>=0x1f300&&c<=0x1f343)||(c>=0x1f980&&c<=0x1f9af) ? 3 :
                (c>=0x1f344&&c<=0x1f37f)||(c>=0x1f950&&c<=0x1f96f)||(c>=0x1fad0&&c<=0x1fadf) ? 4 :
                (c>=0x1f680&&c<=0x1f6ff)||(c>=0x1f3d0&&c<=0x1f3ff) ? 6 :
                c>=0x1f380&&c<=0x1faff ? 5 : 7
            // Restore the original variation selectors for sending.
            var parts=files[keys[key]].split(".")[0].split("-"),symbol=""
            for(var a=0;a<parts.length;++a){
                var cp=parseInt(parts[a],16)
                if(cp<65536)symbol+=String.fromCharCode(cp)
                else {cp-=65536;symbol+=String.fromCharCode(0xd800+(cp>>10),0xdc00+(cp&1023))}
            }
            if(symbol.length===1)symbol+="\ufe0f"
            groups[g].push(symbol)
        }
    }
    return groups[group]
}

// Keep line breaking and link detection in native Labels. Reserve room for
// inline artwork, breaking between runs only. Bound controls per list item.
function bubbleRows(text) {
    if (!text) return []
    var parts=[]
    display(text,parts)
    if (!parts.length || parts.length===1 && !parts[0].asset) return []
    var rows=[], row=[], width=0, icons=0
    for(var i=0;i<parts.length;++i){
        var part=parts[i]
        var cost=part.asset ? 4 : Math.min(52,part.text.length*2.2)
        if(row.length && (width+cost>52 || (part.text && part.text.indexOf("\n")>=0))){
            rows.push(row)
            row=[];width=0
        }
        row.push(part)
        width+=cost
        if(part.asset && ++icons===48 && i+1<parts.length){
            rows.push(row)
            row=[{text:text.substring(part.end)}]
            break
        }
    }
    if(row.length) rows.push(row)
    return rows
}
