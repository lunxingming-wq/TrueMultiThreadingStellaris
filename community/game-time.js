// MIT. Detect malformed or discontinuous ranges instead of averaging partial runs.
'use strict'
function serial(date) {
    const m = /^(\d{1,6})\.(\d{1,2})\.(\d{1,2})$/.exec(date)
    if (!m || +m[2] < 1 || +m[2] > 12 || +m[3] < 1 || +m[3] > 30) {
        throw new Error('Invalid game date / 日期错误 ' + date)
    }
    return +m[1] * 360 + (+m[2] - 1) * 30 + +m[3] - 1
}

function analyze(text, start, end) {
    const lo = start ? serial(start) : -1
    const hi = end ? serial(end) : Infinity
    if (hi <= lo) throw new Error('End must follow start / 结束日期须晚于开始日期')
    const samples = []
    let last
    for (const line of text.split(/\r?\n/)) {
        const fields = line.trim().split(/\s+/)
        if (fields[1] !== 'Day') continue
        const date = fields[0]
        const tick = serial(date)
        // A Day row at T reports the interval ending at T.
        if (tick <= lo || tick > hi) continue
        if (fields.length !== 3 || !/^\d+(\.\d+)?$/.test(fields[2])) {
            throw new Error('Invalid Day value / 计时值异常 ' + date)
        }
        const ms = +fields[2] * 1000
        if (!Number.isFinite(ms) || (last !== undefined && tick !== last + 1)) {
            throw new Error('Invalid or non-contiguous days / 缺日、重复或数据异常 ' + date)
        }
        samples.push({date, ms})
        last = tick
    }
    if (!samples.length || (start && serial(samples[0].date) !== lo + 1) || (end && last !== hi)) {
        throw new Error('Incomplete range / 日期范围不完整，请检查记录首尾')
    }
    const n = samples.length
    const sorted = samples.map(s => s.ms).sort((a,b) => a - b)
    const pct = p => sorted[Math.ceil(n * p) - 1]
    const seconds = sorted.reduce((sum,x) => sum+x, 0) / 1000
    if (!(seconds > 0 && Number.isFinite(seconds))) throw new Error('No valid elapsed time')
    const worst = samples.find(x => x.ms === sorted[n-1])
    return {
        days:n, seconds, daysPerSecond:n/seconds,
        p50:pct(.50), p95:pct(.95), p99:pct(.99), peak:worst.ms, peakRecord:worst.date,
        over1000:sorted.filter(ms => ms > 1000).length,
        first:samples[0].date, last:samples[n-1].date,
        samples
    }
}
if (typeof module !== 'undefined' && module.exports) {
    module.exports = {serial, analyze}
    if (require.main === module) {
        const fs = require('node:fs')
        const [start,end,...files] = process.argv.slice(2)
        if (!files.length) throw new Error('node game-time.js START END FILE.tsv [FILE2.tsv ...]')
        for (const path of files) {
            const {samples, ...summary} = analyze(fs.readFileSync(path,'utf8'),start,end)
            console.log(JSON.stringify(summary))
        }
    }
}
