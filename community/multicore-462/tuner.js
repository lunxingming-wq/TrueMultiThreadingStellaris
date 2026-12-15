// MIT. All input is local. Interpret a single TMTS 1.2.0 startup and real game-timer TSVs.
'use strict'
const MultiCore = (() => {
    const timing = typeof module !== 'undefined' ? require('../game-time.js') : {serial, analyze}
    const poolKeys = ['OPT_DAILY_THREADS', 'OPT_S4_DAILY_THREADS', 'OPT_S5_DAILY_THREADS', 'OPT_S6_RENDER_THREADS']
    const poolNames = ['daily','s4_daily','s5_daily','s6_render']
    const mean = a => a.reduce((s,x) => s + x, 0) / a.length
    function ensure(value, message) {
        if (!value) throw new Error(message)
    }
    function readLog(text) {
        ensure(typeof text === 'string' && text.length < 8 * 1024 * 1024, '日志为空或过大 / Check log size')
        const sessions = [...text.matchAll(/\bstellaris_mt v([^\s]+) initialized/g)]
        ensure(sessions.length === 1 && sessions[0][1] === '1.2.0' && /TARGET: [^\r\n]*v4\.6\.2 \(9281\)/.test(text),
            '需要一次 v1.2.0 + 群星 4.6.2 (9281) 的启动日志 / Wrong or mixed versions')
        ensure(/CONFIG: loaded 25 keys [^\r\n]*skipped_env=0, dup_overridden=0, ignored=0\b/.test(text),
            '请用未改动的自动方案启动，检查重复键和环境变量 / Expected stock 25-key Auto preset')
        const hardware = text.match(/\bphysical=(\d+) logical=(\d+)\b/)
        ensure(hardware && +hardware[1] >= 2 && +hardware[2] >= +hardware[1] && +hardware[2] <= 4096,
            '没有有效的核心信息 / Invalid topology')
        const modules = new Map()
        for (const m of text.matchAll(/\bOPT MODULE\s+(\w+)\s+enabled=(\d) installed=(\d) hooks_ok=(\d+) hooks_failed=(\d+)\s*\|([^\n\r]*)/g)) {
            ensure(!modules.has(m[1]) && m[2] === m[3] && +m[5] === 0, '有重复或失败的模块 / Module failed or repeated')
            modules.set(m[1], {on:m[2] === '1', summary:m[6]})
        }
        const number = (id, pattern) => {
            const mod = modules.get(id)
            const match = mod && mod.on && mod.summary.match(pattern)
            ensure(match, '缺少已启用的模块 / Check module ' + id)
            return +match[1]
        }
        const workers = number('scheduler', /\bsmt=(\d+)\(auto=1\b/)
        ensure(workers > 0 && /\baffinity=1\b/.test(modules.get('scheduler').summary) && modules.has('allocator'),
            '请先运行自动调度配置 / Use a stock Auto preset first')
        const counts = poolNames.map(id => number(id, /\b(?:threads|thr)=(\d+)\b/))
        ensure(counts.every(n => n > 0 && n <= 32), '线程池数据超出范围 / Unexpected pool size')
        const hz = number('s6_render', /\bfast_hz=(-?\d+)\b/)
        const allocator = modules.get('allocator').on
        return {physical:+hardware[1],logical:+hardware[2],workers,counts,hz,allocator}
    }

    // Limit only the measured auxiliary pools. Keep the topology-aware scheduler enabled.
    function plan(log) {
        const candidates = [{id:'A', pools:[...log.counts], changes:[]}]
        const ids = new Set([log.counts.join()])
        for (const [id, indexes] of [['R',[3]],['D',[0,1,2]],['B',[0,1,2,3]]]) {
            const pools = [...log.counts], changes = []
            for (const i of indexes) {
                if (pools[i] < 4) continue
                const cap = Math.min(8, Math.ceil(pools[i] / 2))
                pools[i] = cap
                changes.push([poolKeys[i],cap])
            }
            if (!ids.has(pools.join())) {
                ids.add(pools.join())
                candidates.push({id,pools,changes})
            }
        }
        return candidates
    }
    function configure(template, candidate) {
        ensure(/^MTS_SMT_THREADS\s*=\s*0\b/m.test(template) && /^MTS_OPT_AFFINITY\s*=\s*1\b/m.test(template),
            '请用自动调度模板 / Auto template required')
        let ini = template
        for (const [key,value] of candidate.changes) {
            ensure(poolKeys.includes(key) && Number.isInteger(value) && value >= 2 && value <= 8,
                '无效的试验参数 / Invalid parameter')
            const token = new RegExp('^# MTS_' + key + '[ \\t]*=[ \\t]*8\\b', 'gm')
            ensure((ini.match(token) || []).length === 1 && !new RegExp('^MTS_'+key+'\\s*=', 'm').test(ini),
                '模板不匹配 / Template mismatch')
            ini = ini.replace(token, 'MTS_' + key + ' = ' + value)
        }
        return ini
    }
    function formatDate(day) {
        const m = Math.floor(day / 30) % 12 + 1
        return Math.floor(day / 360) + '.' + String(m).padStart(2,'0') + '.' + String(day % 30 + 1).padStart(2,'0')
    }
    function readTiming(text) {
        ensure(typeof text === 'string' && text.length > 0 && text.length <= 16*1024*1024, '计时文件为空或超过 16 MiB / Bad size')
        const run = timing.analyze(text)
        ensure(run.samples.every(x => x.ms >= 0.001 && x.ms <= 3600000), '存在零耗时或无效记录 / Invalid duration')
        // Only use the last sub-step when all ten Micro values reconcile with their Day.
        const closing = []
        let micros = []
        for (const line of text.split(/\r?\n/)) {
            const cols = line.trim().split(/\s+/)
            if (cols[1] === 'Micro') {
                if (micros.length <= 10) micros.push(cols.length===3 && /^\d+(\.\d+)?$/.test(cols[2]) ? Number(cols[2])*1000 : NaN)
            } else if (cols[1] === 'Day') {
                const sum = micros.reduce((s,x)=>s+x,0)
                const ok = micros.length===10 && Math.abs(sum - Number(cols[2])*1000)<=0.02
                closing.push(ok ? micros[9] : null)
                micros = []
            }
        }
        return {first:timing.serial(run.first)-1, last:timing.serial(run.last), days:run.samples.map(x => x.ms), closing}
    }
    function summarize(run,start,days) {
        const data = run.days.slice(start-run.first,start-run.first+days)
        ensure(data.length === days && data.every(x=>Number.isFinite(x) && x>0), '计时不完整 / Incomplete timing')
        const seconds = data.reduce((a,b)=>a+b,0)/1000
        ensure(Number.isFinite(seconds) && seconds>0, '无效用时 / Invalid time')
        const monthly = data.filter((_,i)=>(start+i+1)%30 === 0)
        const last = []
        for(let i=29;i<days;i+=30) last.push(run.closing[start-run.first+i])
        const lastStep = last.every(Number.isFinite) ? mean(last) : null
        const sorted = [...data].sort((a,b)=>a-b)
        return {seconds, p99:sorted[Math.ceil(data.length*.99)-1], month:mean(monthly), peak:sorted.at(-1),lastStep}
    }

    // Use a common set of complete months, requiring the same first recorded date.
    // Prefer no change when a faster average comes with a larger tail or inconsistent replicates.
    function compare(groups, warmupMonths=2, maxDays=180) {
        const keys = Object.keys(groups)
        ensure(keys.length>=2 && keys.includes('A') && keys.every(k=>['A','R','D','B'].includes(k)),
            '至少选择原配置和一个候选 / Add baseline A and one candidate')
        ensure(Number.isInteger(warmupMonths) && warmupMonths>=1 && Number.isInteger(maxDays) && maxDays>=90 && maxDays%30===0, '日期设置错误 / Date range')
        const n = groups.A.length
        ensure(n>=2 && keys.every(k=>groups[k].length===n), '每组至少两轮，轮数须相同 / Use equal groups of two or more')
        const all = Object.values(groups).flat(), first = all[0].first
        ensure(all.every(run=>run.first === first), '起始日期不一致 / Start dates differ')
        const start = (Math.floor(first/30)+warmupMonths)*30
        const end = Math.min(start+maxDays,...all.map(run=>Math.floor(run.last/30)*30))
        const days = end-start
        ensure(days >= 90, '共同区间不足三个月，请多跑几个月 / Need three full months after warmup')
        const seen = new Set()
        const rows = keys.map(id=>{
            const data = groups[id].map(run=>{
                const signature = run.days.slice(start-first,end-first).join(',')
                ensure(!seen.has(signature), '计时内容重复，请勿重复使用同一轮 / Duplicate timing data')
                seen.add(signature)
                return summarize(run,start,days)
            })
            const average = key => mean(data.map(r=>r[key]))
            const lastStep = data.every(x=>x.lastStep!==null) ? average('lastStep') : null
            return {id,data,lastStep,seconds:average('seconds'),p99:average('p99'),month:average('month'),peak:Math.max(...data.map(x=>x.peak))}
        })
        const base = rows.find(x=>x.id==='A')
        for (const r of rows) {
            r.gain = 100*(base.seconds/r.seconds-1)
            r.tail = 100*(r.p99/base.p99-1)
            r.boundary = 100*(r.month/base.month-1)
            // Require non-overlapping time ranges. This is a screen, not a significance test.
            const spread = values => values.map(x=>x.seconds)
            r.clear = Math.max(...spread(r.data)) < Math.min(...spread(base.data))
            r.accepted = r.clear && r.gain>=3 && r.tail<=5 && r.boundary<=5 && r.peak<=base.peak*1.10
        }
        const best = rows.filter(r=>r.accepted).sort((a,b)=>a.seconds-b.seconds || a.p99-b.p99)[0] || base
        return {start:formatDate(start),end:formatDate(end),days,rounds:n,rows,best:best.id}
    }
    return {readLog, plan, configure, readTiming, compare, formatDate}
})()
if (typeof module !== 'undefined') module.exports = MultiCore
