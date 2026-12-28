// SPDX-License-Identifier: MIT
'use strict'
const timing = typeof module === 'undefined' ? {analyze, serial} : require('../game-time.js')

function input(text, start='', end='') {
    text = text.replace(/^\uFEFF/,'').trim()
    if (!text) throw Error('文件为空。')
    const header = text.split(/\r?\n/,1)[0].trim()
    if (header === 'frame_ms' || header === 'MsBetweenPresents') {
        if (start || end) throw Error('画面间隔文件不含日期，请先截取同一游戏时段，再清空日期框。')
        const ms = text.split(/\r?\n/).slice(1).map((line,i)=>{
            const s=line.trim(), value=Number(s)
            if (!/^\d+(?:\.\d+)?$/.test(s) || !Number.isFinite(value) || value <= 0)
                throw Error('画面间隔第 '+(i+2)+' 行无效，应为正数，单位毫秒。')
            return value
        })
        if (!ms.length) throw Error('缺少画面间隔。')
        return {mode:'frames',ms}
    }
    const result = timing.analyze(text,start,end)
    return {mode:'days', ms:result.samples.map(s=>s.ms), dates:result.samples.map(s=>s.date)}
}

function stats(values, threshold) {
    const sorted = values.slice().sort((a,b)=>a-b)
    const n = sorted.length, peak=sorted[n-1]
    let total=0, excess=0, count=0
    for (const x of sorted) {
        total += x
        if (x>threshold) { excess+=x-threshold; ++count }
    }
    if (!n || !Number.isFinite(total) || total<=0) throw Error('缺少有效计时。')
    return {n, seconds:total/1000, rate:n*1000/total, p99:sorted[Math.ceil(.99*n)-1],
        peak, count, perMinute:count*60000/total, excess:excess/1000, worst:values.indexOf(peak)}
}

function compare(a,b,threshold=150) {
    if (!Number.isFinite(threshold) || threshold < 1 || threshold > 60000)
        throw Error('阈值应在 1 至 60,000 毫秒之间。')
    if (a.mode !== b.mode) throw Error('两份文件须同为逐日记录或同为画面间隔。')
    const days = a.mode === 'days'
    if (days && (a.ms.length !== b.ms.length ||
        timing.serial(a.dates[0]) !== timing.serial(b.dates[0])))
        throw Error('两份记录的起止日期不一致，请指定共同的开始日期和结束日期。')
    const A=stats(a.ms,threshold), B=stats(b.ms,threshold)
    const changed = days ? a.dates.map((date,i)=>({date, a:a.ms[i], b:b.ms[i], delta:b.ms[i]-a.ms[i]}))
        .filter(x=>Math.max(x.a,x.b)>threshold && x.delta!==0)
        .sort((x,y)=>Math.abs(y.delta)-Math.abs(x.delta)).slice(0,8) : []
    return {days,A,B,changed,throughput:days ? 100*(A.seconds/B.seconds-1) : null}
}
if (typeof module !== 'undefined') module.exports={input,compare}
