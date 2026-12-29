const fs=require("fs"),vm=require("vm"),assert=require("assert")
const art={}
vm.runInNewContext(fs.readFileSync("assets/emojimap.js","utf8").replace(".pragma library",""),art)
const all=new Set()
for(let g=0;g<8;g++){
 for(let i=0;i<art.count(g);i++){
  const key=art.symbolAt(g,i)
  let name=art.emojiAsset(key).split('/').pop()
  assert(name&&fs.existsSync('assets/emoji/'+name),key)
  assert(key.length<=32)
  let k=art.indexOfKey(key.replace(/\ufe0f/g,''))
  assert.equal(art.display('a'+key+'b'),'a'+String.fromCharCode(0xe800+k)+'b',name)
  all.add(name)
 }
}
assert.equal(all.size,4009)
for(const msg of ["Čau! 123.45","# * 543", "Živjo 👋".slice(0,6), "한국어", "字句"]) assert.equal(msg,art.display(msg))
for(const key of ['🫠','🥹','🫶🏽','🏳️‍🌈','👨‍👩‍👧‍👦','🇧🇦','❤️‍🔥','1️⃣','🫩']){
 assert(art.emojiAsset(key));assert.equal(art.display(key+key).length,2)
}
const src=fs.readFileSync("assets/main.qml","utf8")
function run(tag,from,env){
 const a=src.indexOf(tag,src.indexOf(from));assert(a>=0)
 const i=src.indexOf('{',a);let j=i+1,d=1
 while(d){if(src[j]==='{')d++;if(src[j]==='}')d--;j++}
 vm.runInNewContext('(function()'+src.slice(i,j)+')()',env)
}
let page={},triggered=[],item={eventId:'a',msgtype:'m.text',body:'hello'},model={roomId:'r',bubbleTap:(...args)=>triggered.push(args)}
let ctx={dataModel:{data:()=>item},messageView:{lastSwipe:0},indexPath:[0],navigationPane:{top:page},conversationRoot:page,chatId:'r',messageListModel:model}
run('onTriggered:', 'id: messageView',ctx)
assert.deepEqual(triggered,[['r','a',false]])
item.mediaMxc='mxc://abc';run('onTriggered:', 'id: messageView',ctx)
assert(triggered[1][2]);item.isRedacted=true;run('onTriggered:', 'id: messageView',ctx);assert.equal(triggered.length,2)
let reactions=[],inserted=[],chooser={mode:'react',room:'r',target:'a',origin:{chatId:'r',insertEmoji:k=>inserted.push(k)}}
Object.assign(ctx,{chooser,symbol:'🫶🏽',navigationPane:{top:chooser,pop:()=>{}}})
model.reactTo=(...a)=>reactions.push(a)
function pick(){run('onChosen:', 'id: chooser',ctx)}
pick();model.roomId='other';pick();assert.deepEqual(reactions,[['r','a','🫶🏽']])
chooser.mode='write';pick();assert(!inserted.length);model.roomId='r';pick();assert.deepEqual(inserted,['🫶🏽'])
chooser.mode='default';pick();assert.equal(model.defaultReaction,'🫶🏽')
console.log("PASS",all.size,"picker assets, display sequences, text, media, redactions, reaction and draft routing")

let field={text:"A B"},saved=null
field.editor={selectedText:" ",selectionStart:1,selectionEnd:2,cursorPosition:2,
 setSelection(a,b){this.selectionStart=a;this.selectionEnd=b},
 insertPlainText(k){field.text=field.text.slice(0,this.selectionStart)+k+field.text.slice(this.selectionEnd)}}
model.rememberEmoji=k=>{ctx.recent=k};model.setDraft=(id,txt)=>saved=txt
ctx.composer=field;ctx.isRecording=false;ctx.key="🫠";ctx.navigationPane.showEmoji=()=>{}
run("function openEmoji()", "id: conversationRoot",ctx)
run("function insertEmoji(key)", "id: conversationRoot",ctx)
assert.equal(saved,"A🫠B")
ctx.messageListModel.roomId="new";ctx.key="🙈";run("function insertEmoji(key)", "id: conversationRoot",ctx)
assert.equal(saved,"A🫠B")
console.log("PASS replacement at selection, Unicode draft and room change")

const finger="\ud83e\udec6"
assert.equal(art.emojiAsset(finger),"asset:///emoji/1fac6.png")
assert(!art.quick.includes(finger))
const sample="Ana "+finger+" \ud83e\udef6\ud83c\udffd"
assert.equal(art.display(sample).length,7)
assert(!src.includes("Art.display(contactName)") && src.includes("value: roomRow.visibleName"))
assert(src.includes('value: navigationPane.shield ? "Super Shy" : contactName'))
const many=art.quick.slice(0,15).map((key,i)=>({key,count:i+1}))
assert.equal(art.expandedReactions(many).split("   ").length,15)
assert.equal(art.expandedReactions(many.slice(0,6)),"")
assert(art.quick.every(k=>art.emojiAsset(k)))
console.log("PASS fingerprint names, modern favorites and reaction overflow")

const pages=new Set()
for(let sheet=0;sheet<art.starts[8];++sheet){
 let valid=0
 for(let slot=0;slot<32;++slot){
  let symbol=art.pageSymbol(sheet,slot)
  if(!symbol)continue
  pages.add(art.emojiAsset(symbol));valid++
 }
 assert(valid>0)
}
assert(pages.size===4009 && pages.has(art.emojiAsset(finger)))
console.log("PASS",art.starts[8],"continuous pages, 4009 images, fingerprint outside favorites")

const nativeName=fs.readFileSync("assets/ProfileName.qml","utf8")
const profileCode=nativeName.slice(nativeName.indexOf("function redraw()"),nativeName.indexOf("onCreationCompleted:"))
const cells=[]
function create(picture){return {picture,destroy(){this.dead=true}}}
let profile={Art:art,mounted:true,budget:468,iconSide:30,initial:false,
  wordDef:{createObject:()=>create(false)},iconDef:{createObject:()=>create(true)},
  line:{count:()=>cells.length,at:i=>cells[i],insert:(i,x)=>cells.splice(i,0,x),
        remove:x=>cells.splice(cells.indexOf(x),1)}}
vm.createContext(profile)
vm.runInContext(profileCode,profile)
function paint(name,initial=false){
 profile.value=name;profile.initial=initial;profile.redraw()
 return cells.map(c=>c.picture?c.imageSource:c.text)
}
const original="\u674e\u660e"
assert.deepEqual(paint(original),[original])
let checked=0
for(let g=1;g<8;g++)for(let i=0;i<art.count(g);i++){
 const symbol=art.symbolAt(g,i),png=art.emojiAsset(symbol)
 assert.deepEqual(paint(original+symbol+" Ana"),[original,png," Ana"])
 assert.deepEqual(paint(symbol+" J",true),[png])
 checked++
}
assert.equal(checked,4009)
assert.deepEqual(paint("Ana "+finger+"\ufe0f"),["Ana ","asset:///emoji/1fac6.png"])
assert.deepEqual(paint("Super Shy"),["Super Shy"])
assert.deepEqual(paint(""),[])
assert.deepEqual(paint("A\u0301lice",true),["A\u0301"])
assert.deepEqual(paint("Edwin"),["Edwin"])
console.log("PASS 4009 profile names and avatar initials, fingerprint, Chinese text, accents, masking and row recycling")

const lock="\ud83d\udd12",photo="\ud83d\udcf7"
const previewExpr=src.match(/value: (roomRow\.hiddenChat \? "Preview hidden".*)/)[1]
function preview(text,hidden=false,typing=false){
 return paint(vm.runInNewContext(previewExpr,{roomRow:{hiddenChat:hidden},ListItemData:{lastBody:text,isTyping:typing}}))
}
assert.deepEqual(preview(photo+" Photo"),["asset:///emoji/1f4f7.png"," Photo"])
assert.deepEqual(preview("\ud83d\uddbc\ufe0f Meme"),["asset:///emoji/1f5bc.png"," Meme"])
assert.deepEqual(preview(lock+" Encrypted message"),["asset:///emoji/1f512.png"," Encrypted message"])
assert.deepEqual(preview(photo+" Photo",true),["Preview hidden"])
assert.deepEqual(preview(photo+" Photo",false,true),["Typing..."])
assert.deepEqual(preview("Recovered text"),["Recovered text"])
assert.deepEqual(preview(""),["Open conversation"])
const notifications=fs.readFileSync("src/matrix/notificationmanager.cpp","utf8")
for(const label of ["Photo","Video","Voice message","File"])
 assert(notifications.includes('preview = QString::fromLatin1("'+label+'")'))
console.log("PASS PNG camera, meme, lock, privacy, typing, restored text and plain Hub labels")

for(const filename of all){
    const symbol=String.fromCodePoint(...filename.slice(0,-4).split("-").map(x=>parseInt(x,16)))+"\ufe0f"
    const pieces=art.bubbleRows("中文"+symbol+"!").flat()
    assert.equal(pieces[0].text,"中文")
    assert.equal(pieces[1].asset,art.emojiAsset(symbol))
    assert.equal(pieces[2].text,"!")
}
assert.equal(art.bubbleRows("中文 only").length,0)
assert.equal(art.bubbleRows("🐰".repeat(48)+"hello").flat().pop().text,"hello")
assert.equal(art.bubbleRows("😂😂").flat().length,2)
console.log("PASS mixed chat bubbles and long emoji runs")
