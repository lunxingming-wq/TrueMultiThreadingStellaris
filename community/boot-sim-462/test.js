'use strict'
const assert=require('node:assert/strict'),fs=require('node:fs'),path=require('node:path')
const kit=require('./pair.js')
const read=f=>fs.readFileSync(path.join(__dirname,f),'utf8')
for(const id of ['G','I']){
    const source=read('../presets-120-13490f/config/'+id+'.ini')
    const out=kit.variant(source,'B')
    assert.equal(kit.variant(source,'A'),source)
    assert.equal(out,source.replace(/^MTS_OPT_AFFINITY[ \t]*=[ \t]*1/m,s=>s.slice(0,-1)+'0'))
    assert.notEqual(out,source)
    assert.throws(()=>kit.variant(out,'B'))
    assert.throws(()=>kit.variant(source+'\nMTS_OPT_AFFINITY=0','A'))
    assert.throws(()=>kit.variant(source+'\nMTS_SMT_THREADS=12','B'))
    assert.throws(()=>kit.variant(source,'X'))
}
function fixture(a,round,cpu=24){
    const mt=[
        '[tid= 10] stellaris_mt v1.2.0 initialized',
        'CPU: Sample | physical='+cpu+' logical='+cpu,
        'TARGET: Corona Borealis v4.6.2 (9281)',
        'CONFIG: loaded 25 keys from x (skipped_env=0, dup_overridden=0, ignored=0)',
        'OPT MODULE scheduler enabled=1 installed=1 hooks_failed=0 | affinity='+a+'(strict=0) smt=16(auto=1)',
        'OPT MODULE allocator enabled=0 installed=0 hooks_failed=0 | disabled',
        'OPT MODULE s6_render enabled=1 installed=1 hooks_failed=0 | fast_hz=40'
    ].join('\n')
    const boot='[Thread 10] Startup real time: '+(a?175000:140000)+' ms\n- init application: 135000 ms\nRecalc cached data real time: 987 ms'
    const tsv=Array.from({length:239},(_,i)=>{
        const d=i+2
        return (2200+Math.floor(d/360))+'.'+(1+Math.floor(d/30)%12)+'.'+(d%30+1)+' Day '+(d<=60?1:(0.13+round*.001+(d%30===0?.42:0)))
    }).join('\n')
    return [mt,boot,tsv,a?'A':'B',0]
}
const inputs=[fixture(1,0),fixture(0,1),fixture(0,2),fixture(1,3)]
const runs=inputs.map(v=>kit.measure(...v))
assert.equal(runs[0].threads,16)
assert(Math.abs(runs[0].seconds-(.13*180+.42*6))<1e-6)
assert.equal(runs[0].month,550)
const summary=kit.compare(runs)
assert.equal(summary.saved,35)
assert.equal(summary.alternative,true)
const withChange=changes=>runs.map((r,i)=>!r.choice||r.choice==='A'?r:{...r,...changes})
for(const k of ['peak','month','p99','seconds'])assert.equal(kit.compare(withChange({[k]:runs[1][k]*1.2})).alternative,false)
assert.equal(kit.compare(withChange({startup:176})).alternative,false)
for(const overrides of [{threads:20},{machine:'another'},{first:123},{allocator:1},{choice:'A'}]){
    assert.throws(()=>kit.compare(withChange(overrides)))
}
assert.throws(()=>kit.compare([runs[0],runs[1],runs[1],runs[3]]))
for(const [index,from,to] of [
    [0,'auto=1','auto=0'],[0,'9281','9282'],[0,'hooks_failed=0','hooks_failed=1'],
    [0,'skipped_env=0','skipped_env=1'],[0,'loaded 25','loaded 28'],[0,'affinity=1','affinity=0'],
    [0,'1.2.0','1.1.0'],[0,'fast_hz=40','fast_hz=30'],[1,'Thread 10','Thread 11'],
    [1,'175000','100'],[2,'2200.4.1','2200.4.2'],[2,'2200.9.1','2200.9.3']
]){
    const bad=inputs[0].slice()
    bad[index]=bad[index].replace(from,to)
    assert.throws(()=>kit.measure(...bad),from)
}
for(const i of [0,1,2]){
    const bad=inputs[0].slice()
    bad[i]+='\n'+inputs[0][i]
    assert.throws(()=>kit.measure(...bad))
}
console.log('Passed: two INI pairs, 24C/24T fixture, dates, phase separation, input validation and regression guards.')