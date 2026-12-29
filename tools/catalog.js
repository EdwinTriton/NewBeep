const fs=require('fs'),vm=require('vm'),a={}
const path='assets/emojimap.js'
const src=fs.readFileSync(path,'utf8').replace('.pragma library','')
vm.runInNewContext(src,a)
let groups=[""]
for(let i=1;i<=7;i++){
 let items=a.collection(i)
 // Put base forms before variants so popular gestures aren't buried.
 items.sort((x,y)=>Number(/[\ud83c][\udffb-\udfff]/.test(x))-Number(/[\ud83c][\udffb-\udfff]/.test(y)))
 groups.push(items.map(k=>String.fromCharCode(0xe800+a.indexOfKey(k.replace(/\ufe0f/g,'')))).join(''))
}
const catalog=JSON.stringify(groups).replace(/[\ue800-\uf7ff]/g,ch=>'\\u'+ch.charCodeAt(0).toString(16))
const f=src.slice(0,src.indexOf('var groups=null'))+'var groups='+catalog+'\n'+fs.readFileSync('tools/emoji_page.js','utf8')
fs.writeFileSync(path,'.pragma library'+f)
