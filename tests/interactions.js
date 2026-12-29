// Replay the shipped QML handlers using a small set of mock BB10 inputs.
const fs=require("fs"),assert=require("assert"),vm=require("vm");
const src=fs.readFileSync("assets/main.qml","utf8");
function handler(tag,at=""){
 const start=src.indexOf(tag,src.indexOf(at));assert(start>=0);
 const a=src.indexOf("{",start);
 let b=a,depth=0;
 do{if(src[b]==="{")depth++;else if(src[b]==="}")depth--;b++;}while(depth);
 return "(function()"+src.slice(a,b)+")()";
}
let replies=0,focus=0,opens=0;
let env={ui:{du:n=>9*n},hostList:{canSwipe:true,focusReply:()=>focus++},rowIdentity:"evt",
 ListItemData:{actions:{reply:()=>replies++}}};
let code=handler("onTouchCapture:","id: messageRow");
function run(type,x,y){
 env.event={windowX:x,windowY:y,isDown:()=>type==="down",isCancel:()=>type==="cancel",isUp:()=>type==="up"};
 vm.runInNewContext(code,env);
}
run("down",300,300);run("move",230,317);run("move",210,320);run("up",205,320);
assert.equal(replies,1);assert.equal(focus,1);
run("down",300,300);run("move",290,340);run("up",200,346);
run("down",300,300);run("cancel",220,300);run("up",200,300);
run("down",300,300);env.rowIdentity="other";run("up",200,300);
assert.equal(replies,1);
run("down",300,300);run("up",236,288);assert.equal(replies,2);
let page={},state={conversationRoot:page,navigationPane:{top:page,openVideo:()=>opens++},messageListModel:{roomId:"a"},chatId:"a",reelLoading:true,reelUrl:"movie",reelWatcher:{instagramUrl:"other",ok:true}};
let callback=handler("onReelWatcherChanged:");
function finish(){vm.runInNewContext(callback,state)}
finish();assert(state.reelLoading);state.reelWatcher.instagramUrl="movie";finish();finish();
assert.equal(opens,1);assert(!state.reelLoading);
state.reelLoading=true;state.reelUrl="movie";state.navigationPane.top={};finish();assert.equal(opens,1);
state.navigationPane.top=page;state.reelLoading=true;state.reelUrl="movie";state.reelWatcher.ok=false;finish();assert(state.reelError&&!state.reelLoading);
console.log("PASS: swipe threshold, one-shot, cancel, vertical, row reuse, stale/duplicate reel callbacks and errors");

// ETA is an explicit insertion into the selected chat; never send automatically.
let pageEta={},inbox={},taken=0,draft="",etaEnv={chatId:"one",conversationRoot:pageEta,
 navigationPane:{top:pageEta,shield:false},composer:{text:"Hey!",requestFocus(){},editor:{}},
 messageListModel:{roomId:"two",sending:false,setDraft:(id,t)=>draft=t},
 beepStyle:{takeEta:()=>++taken===1?"I should arrive around 10:00.":""}};
let insert=handler("onClicked:",'text: "Insert ETA');
vm.runInNewContext(insert,etaEnv);assert.equal(taken,0);
etaEnv.messageListModel.roomId="one";etaEnv.navigationPane.shield=true;
vm.runInNewContext(insert,etaEnv);assert.equal(taken,0);
etaEnv.navigationPane.shield=false;vm.runInNewContext(insert,etaEnv);
assert.equal(draft,"Hey! I should arrive around 10:00.");
vm.runInNewContext(insert,etaEnv);assert.equal(etaEnv.composer.text,draft);
let toggles=0,privacy={matrixApi:{loggedIn:true},event:{shiftPressed:true,unicode:"Y"},
 navigationPane:{top:inbox,ready:true},inboxPage:inbox,notifications:{toggleShy:()=>toggles++},
 searchField:{focused:true}};
const shortcut=handler("onKeyPressed:");
vm.runInNewContext(shortcut,privacy);assert.equal(toggles,0);
privacy.searchField.focused=false;vm.runInNewContext(shortcut,privacy);assert.equal(toggles,1);
privacy.navigationPane.top={canHide:true};vm.runInNewContext(shortcut,privacy);assert.equal(toggles,2);
const alerts=fs.readFileSync("src/matrix/notificationmanager.cpp","utf8");
const mask=alerts.indexOf('title="NewBeep";'), body=alerts.indexOf('preview="New message";');
assert(mask>0 && body>mask && body<alerts.indexOf("notification->setTitle(title)") && body<alerts.indexOf("hub.publish("));
console.log("PASS: Super Shy shortcuts, notification ordering, draft preservation, stale chat guard, ETA insertion");
