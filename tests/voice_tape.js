const fs = require('fs'), vm = require('vm'), assert = require('assert')
const qml = fs.readFileSync('assets/main.qml','utf8')
const tape = fs.readFileSync('assets/VoiceTape.qml','utf8')
const sent = []
const ctx = vm.createContext({
    audioRecorder:{duration:0,reset(){this.duration=0;return 0}},
    messageListModel:{sendAudio:(path,ms)=>sent.push([path,ms])},
    recordingPath:'a',isRecording:true,voiceMs:0,audioError:''
})
ctx.conversationRoot=ctx
const discarded=[]
ctx.mediaManager={discardRecording(path){discarded.push(path);return true}}
vm.runInContext(tape.slice(tape.indexOf('function stamp'),tape.indexOf('layout:')),ctx)
for (const [seconds,label] of [[0,'00:00'],[9,'00:09'],[59,'00:59'],[60,'01:00'],[3599,'59:59'],[3600,'60:00'],[6000,'100:00']])
    assert.strictEqual(ctx.stamp(seconds),label)
for(let ms=0; ms<=180000; ms+=100) assert.strictEqual(ctx.sweep(ms),ms%60000/60000)
vm.runInContext(qml.slice(qml.indexOf('function cancelVoice'),qml.indexOf('property bool attachMenuVisible',qml.indexOf('function cancelVoice'))),ctx)
const recorder=qml.split('id: audioRecorder')[1].split('MediaPlayer {')[0]
function tick(ms) {
    ctx.audioRecorder.duration=ms
    vm.runInContext(recorder.split('onDurationChanged: {')[1].split('}')[0],ctx)
}
tick(61000);tick(60900);tick(0)
assert.strictEqual(ctx.voiceMs,61000)
ctx.finishVoice();ctx.finishVoice();tick(70000)
assert.strictEqual(ctx.voiceMs,0)
assert.deepStrictEqual(sent,[['a',61000]])
ctx.isRecording=true;tick(200);ctx.finishVoice()
assert.match(ctx.audioError,/too short/)
ctx.audioError=''
ctx.recordingPath='interrupted';ctx.isRecording=true;tick(3500)
vm.runInContext(recorder.split('onError: {')[1].split(/\n                        }/)[0],ctx)
assert(!ctx.isRecording && !ctx.voiceMs && /interrupted/.test(ctx.audioError))
ctx.isRecording=true;ctx.recordingPath='b';tick(820);ctx.finishVoice()
assert.deepStrictEqual(sent,[['a',61000],['b',820]])
console.log('PASS: tape, rollover, duration, duplicate stop, short, interrupted and repeated recordings')

ctx.audioError='';ctx.recordingPath='cancel';ctx.isRecording=true;tick(12500)
ctx.cancelVoice();ctx.cancelVoice();ctx.finishVoice();tick(13000)
assert(!ctx.isRecording && !ctx.voiceMs && !ctx.recordingPath)
assert.deepStrictEqual(discarded,['interrupted','cancel'])
assert.strictEqual(sent.length,2)
ctx.recordingPath='next';ctx.isRecording=true;tick(840);ctx.finishVoice()
assert.deepStrictEqual(sent[2],['next',840])
console.log('PASS: cancel once, no send on stale callbacks, clean restart')
const left=tape.slice(tape.indexOf('id: eject'),tape.indexOf('layoutProperties: StackLayoutProperties'))
const right=tape.slice(tape.indexOf('id: sendTape'))
assert(tape.indexOf('id: rail') < tape.indexOf('id: sendTape'))
assert(left.includes('asset:///stop.png') && left.includes('accessibility.name: "Cancel and discard voice recording"') && left.includes('onTapped: tape.cancelRequested()'))
assert(right.includes('cassette.png') && right.includes('accessibility.name: "Send voice message"') && right.includes('if (tape.canSend) tape.sendRequested()'))
assert(!tape.includes('Stop to send'))
const strip=qml.split('VoiceTape {')[1].split('layoutProperties:')[0]
const guard=strip.split('canSend:')[1].split('onCancelRequested:')[0].trim()
ctx.chatId='room';ctx.messageListModel.roomId='room';ctx.isRecording=true
ctx.recordingPath='cassette';tick(2300)
const tapSend=()=>{ctx.canSend=vm.runInContext(guard,ctx);vm.runInContext(strip.split('onSendRequested: {')[1].split('}')[0],ctx)}
ctx.messageListModel.roomId='elsewhere';tapSend();assert(ctx.isRecording)
ctx.messageListModel.roomId='room';tapSend();tapSend()
assert.deepStrictEqual(sent[3],['cassette',2300])
ctx.isRecording=true;ctx.recordingPath='stop';tick(1000)
vm.runInContext(strip.split('onCancelRequested:')[1].split('onSendRequested:')[0],ctx)
tapSend();assert.strictEqual(sent.length,4);assert.strictEqual(discarded.at(-1),'stop')
console.log('PASS left stop discards, right cassette sends once, room switch prevents send')

for(const button of [left,right]){
    assert(!button.includes('Label {') && !button.includes('background:'))
    assert(button.includes('layout: DockLayout {}') && button.includes('preferredWidth: ui.du(12)') && button.includes('preferredHeight: ui.du(7)'))
    assert(button.includes('scalingMethod: ScalingMethod.AspectFit'))
}
assert(tape.includes('text: "REC  "'))
console.log('PASS transparent icon-only controls, unchanged touch areas, timer retained')
