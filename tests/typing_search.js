const assert=require('assert'),fs=require('fs'),vm=require('vm')
const qml=fs.readFileSync('assets/main.qml','utf8')
const code=qml.slice(qml.indexOf('function profileHandle(raw)'),qml.indexOf('input {',qml.indexOf('function profileHandle(raw)')))
const parse=vm.runInNewContext('('+code.trim()+')')
for(const h of [' @My.Name_2 ','https://www.instagram.com/My.Name_2/?igsh=demo','instagram.com/my.name_2','https://m.instagram.com/my.name_2/'])assert.equal(parse(h),'my.name_2')
for(const h of ['','@','@foo:server','https://evil.org/bob','@..','@alice.','@a..b','@'+ 'a'.repeat(31),'instagram.com/reel/abc','https://instagram.com/direct/','@a/b','name'])assert.equal(parse(h),'')
const badge=qml.slice(qml.indexOf('id: typingBadge'),qml.indexOf('text: "Typing..."'))
assert(badge.includes('opacity:')&&!badge.includes('visible:'))
assert.equal(qml.split('messageListModel.typingText').length,2)
assert(qml.indexOf('id: typingBadge')<qml.indexOf('Reveal chat'))
const submit=qml.split('id: searchField')[1].split('onSubmitted: {')[1].split('}')[0]
let count=0, opened=0
let ctx={searchField:{text:'@name',igHandle:'name'},navigationPane:{shield:false,openConversation:()=>opened++},roomListModel:{submittedResult:()=>{count++;return {roomId:'test'}}}}
function enter(){vm.runInNewContext('(function(){'+submit+'})()',ctx)}
enter();assert.equal(opened,0)
ctx.searchField={text:'name',igHandle:''};enter();assert.equal(opened,1)
ctx.navigationPane.shield=true;enter();assert.equal(count,2)
console.log('PASS fixed typing overlay, handle validation, explicit profile selection, Super Shy')
