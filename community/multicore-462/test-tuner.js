// Node.js 18+. Synthetic timing inputs exercise selection rules. They are not performance data.
'use strict'
const fs = require('node:fs')
const path = require('node:path')
const assert = require('node:assert/strict')
const tc = require('./tuner.js')
const read = file => fs.readFileSync(path.join(__dirname,file),'utf8')
const base = read('../presets-120-13490f/config/G.ini')
function log(cores, count) {
    const mod = (name, info)=>'OPT MODULE '+name+' enabled=1 installed=1 hooks_ok=1 hooks_failed=0 | '+info
    return [
        'stellaris_mt v1.2.0 initialized',
        'CPU: test | physical='+cores+' logical='+(cores*2),
        'TARGET: Corona Borealis v4.6.2 (9281)',
        'CONFIG: loaded 25 keys from example (skipped_env=0, dup_overridden=0, ignored=0)',
        mod('scheduler','affinity=1(strict=0) smt='+Math.min(32,cores*2)+'(auto=1)'),
        'OPT MODULE allocator enabled=0 installed=0 hooks_ok=0 hooks_failed=0 | disabled',
        mod('daily','threads='+count[0]), mod('s4_daily','thr='+count[1]),
        mod('s5_daily','threads='+count[2]), mod('s6_render','thr='+count[3]+' fast_hz=40')
    ].join('\n')
}
for (const cores of [2,4,6,8,10,12,16,24,32,48,64,96]) {
    const n=Math.min(cores,8), pools=[n,n,n,n>=8?8:n>=4?4:2]
    const info=tc.readLog(log(cores,pools))
    assert.equal(info.physical,cores)
    const choices=tc.plan(info)
    assert.equal(choices.length,cores<4?1:4)
    assert.equal(new Set(choices.map(c=>c.pools.join())).size,choices.length)
    for(const c of choices) {
        assert(c.pools.every((v,i)=>v>=2 && v<=pools[i]))
        const ini=tc.configure(base,c)
        if(c.id==='A')assert.equal(ini,base)
        assert.match(ini,/^MTS_SMT_THREADS\s*=\s*0\b/m)
        assert.match(ini,/^MTS_OPT_ALLOCATOR\s*=\s*0\b/m)
        assert.match(ini,/^MTS_OPT_AFFINITY\s*=\s*1\b/m)
        const active = ini.split(/\r?\n/).filter(l=>l.startsWith('MTS_')).map(l=>l.split('=')[0].trim())
        assert.equal(active.length,new Set(active).size)
        for(const [k,v] of c.changes)assert(ini.includes('MTS_'+k+' = '+v))
    }
}
assert.equal(tc.plan(tc.readLog(log(4,[2,2,2,4]))).length,2)
assert.equal(tc.plan(tc.readLog(log(8,[4,4,4,2]))).length,2)
// A 24-core / 24-thread machine must retain Auto scheduling. No SMT siblings are assumed.
const noSmt=tc.readLog(log(24,[8,8,8,8]).replace('logical=48','logical=24').replace('smt=32','smt=16'))
assert.equal(noSmt.physical,24)
assert.equal(noSmt.logical,24)
assert.equal(noSmt.workers,16)
for(const c of tc.plan(noSmt)){
    const candidate=tc.configure(base,c)
    assert.match(candidate,/^MTS_SMT_THREADS\s*=\s*0\b/m)
    assert.match(candidate,/^MTS_OPT_AFFINITY\s*=\s*1\b/m)
}
const normal=log(8,[8,8,8,8])
for(const bad of ['',normal+normal,normal.replace('v1.2.0','v1.1.0'), normal.replace('9281','b9c5'),
    normal.replace('auto=1','auto=0'),normal.replace('affinity=1','affinity=0'),normal.replace('hooks_failed=0','hooks_failed=1'),
    normal.replace('loaded 25','loaded 26'),normal.replace('skipped_env=0','skipped_env=2'),normal.replace('installed=1','installed=0'),normal.replace('thr=8','thr=0')]) {
    assert.throws(()=>tc.readLog(bad))
}
assert.throws(()=>tc.configure(base,{changes:[['SMT_THREADS',4]]}))
assert.throws(()=>tc.configure(base,{changes:[['OPT_S6_RENDER_THREADS',0]]}))
function make(ms,boundary=ms,spike=ms,n=270,offset=0) {
    const rows = []
    for(let i=1;i<=n;i++){
        const day = tc.formatDate(2200*360+offset+i)
        const time = i===133?spike:i%30===0?boundary:ms
        rows.push(day+'\tDay\t'+(time/1000).toFixed(5))
    }
    return tc.readTiming(rows.join('\n'))
}
const A = [make(100,200),make(101,210)]
const R = [make(90,199),make(92,201)]
const slow = [make(120,190),make(122,198)]
const good = tc.compare({A,R,D:slow})
assert.equal(good.best,'R')
assert.deepEqual([good.start,good.end,good.days],['2200.03.01','2200.09.01',180])
assert.equal(good.rows[0].month,205)
assert.equal(good.rows[0].lastStep,null)
const microRows = count => new Array(count).fill('2200.01.01 Micro 0.01').join('\n')+'\n2200.01.02 Day 0.100000'
assert.equal(tc.readTiming(microRows(10)).closing[0],10)
assert.equal(tc.readTiming(microRows(9)).closing[0],null)
assert.equal(tc.readTiming(microRows(10).replace('0.100000','0.110000')).closing[0],null)
assert.equal(tc.compare({A,R:slow}).best,'A')
assert.equal(tc.compare({A,R:[make(85,250),make(88,249)]}).best,'A')
assert.equal(tc.compare({A,R:[make(85,188,300),make(86,190)]}).best,'A')
assert.equal(tc.compare({A,R:[make(80,180),make(103,190)]}).best,'A')
assert.equal(tc.compare({A,R:[make(99,203),make(99,205)]}).best,'A')
assert.equal(tc.compare({A,R:[make(90,200,90,165),make(91,200)]}).days,90)
assert.throws(()=>tc.compare({A}))
assert.throws(()=>tc.compare({A,R:A}))
assert.throws(()=>tc.compare({A,R:R.slice(0,1)}))
assert.throws(()=>tc.compare({A,R:[make(90,200,90,145),make(91,200)]}))
assert.throws(()=>tc.compare({A,R:[make(90,200,90,270,1),make(91,200)]}))
for(const bad of ['','2200.01.02 Day 0','2200.01.02 Day -1','2200.01.31 Day 1','2200.01.02 Day 1\n2200.01.04 Day 1']) {
    assert.throws(()=>tc.readTiming(bad))
}
console.log('Passed: 12 simulated core counts including 24C/24T, mixed pools, log validation, timing safeguards and conservative selection.')
