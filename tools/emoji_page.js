function count(group) { return group===0 ? quick.length : groups[group].length }
function symbolAt(group,index) {
    if(index<0 || index>=count(group))return ""
    if(group===0)return quick[index]
    var parts=files[groups[group].charCodeAt(index)-0xe800].split(".")[0].split("-"),symbol=""
    for(var a=0;a<parts.length;++a){
        var cp=parseInt(parts[a],16)
        if(cp<65536)symbol+=String.fromCharCode(cp)
        else {cp-=65536;symbol+=String.fromCharCode(0xd800+(cp>>10),0xdc00+(cp&1023))}
    }
    return symbol.length===1?symbol+"\ufe0f":symbol
}

// One continuous page sequence. Tab buttons jump to section boundaries.
var starts=[0]
for(var section=0;section<8;++section)starts.push(starts[section]+Math.ceil(count(section)/32))
function sectionAt(sheet){
    for(var i=1;i<starts.length;++i)if(sheet<starts[i])return i-1
    return 0
}
function pageSymbol(sheet,slot){
    var g=sectionAt(sheet)
    return symbolAt(g,32*(sheet-starts[g])+slot)
}
