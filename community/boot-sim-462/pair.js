// MIT. A matched scheduling comparison. The same preset supplies both files.
'use strict'
const BootSim=(()=>{
    const time = typeof module !== 'undefined' ? require('../game-time.js') : {serial, analyze}
    function check(ok,msg){ if(!ok)throw new Error(msg) }
    function one(text,re,label){
        const rows=[...text.matchAll(re)]
        check(rows.length===1,'请使用一轮完整的'+label)
        return rows[0]
    }
    function variant(base,choice){
        check(['A','B'].includes(choice),'无效方案')
        one(base,/^MTS_SMT_THREADS[ \t]*=[ \t]*0\b/gm,'自动线程配置')
        const key=one(base,/^(MTS_OPT_AFFINITY[ \t]*=[ \t]*)1\b/gm,'自动分配配置')
        for(const name of ['MTS_SMT_THREADS','MTS_OPT_AFFINITY']){
            one(base,new RegExp('^[ \\t]*'+name+'[ \\t]*=','gm'),'无重复项的配置')
        }
        return choice==='A'?base:base.replace(key[0],key[1]+'0')
    }
    function measure(mt,boot,tsv,choice,allocator){
        check(['A','B'].includes(choice)&&[0,1].includes(allocator),'无效对照')
        check(one(mt,/\bstellaris_mt v(\S+) initialized/g,'插件日志')[1]==='1.2.0'&&
            /TARGET: [^\r\n]*v4\.6\.2 \(9281\)/.test(mt),'需要群星 4.6.2（9281）和插件 v1.2.0')
        one(mt,/CONFIG: loaded 25 keys [^\r\n]*skipped_env=0, dup_overridden=0, ignored=0\b/g,'未混用环境变量的配置日志')
        check(!/hooks_failed=[1-9]/.test(mt),'插件有模块加载失败')
        const cfg=one(mt,/OPT MODULE scheduler\s+enabled=1 installed=1 [^\r\n]*?affinity=(\d)\b[^\r\n]*?smt=(\d+)\(auto=1\b/g,'自动线程调度日志')
        check(+cfg[1]===Number(choice==='A'),'核心分配开关与本组不一致')
        const active=one(mt,/OPT MODULE allocator\s+enabled=(\d) installed=(\d)/g,'分配器日志')
        check(+active[1]===allocator&&active[1]===active[2],'两组必须使用相同的分配器选项')
        one(mt,/OPT MODULE s6_render\s+enabled=1 installed=1 [^\r\n]*\bfast_hz=40\b/g,'40 Hz 渲染日志')
        const machine=one(mt,/CPU: ([^\r\n]*?) \| physical=(\d+) logical=(\d+)/g,'处理器日志')
        const threads=+cfg[2]
        check(threads>0&&+machine[2]>0&&+machine[3]>=+machine[2],'处理器信息无效')
        const total=one(boot,/\[Thread\s+(\d+)\]\s+Startup real time:\s+(\d+) ms/g,'启动计时')
        const init=+one(boot,/- init application:\s+(\d+) ms/g,'初始化计时')[1]
        const baseTid=one(mt,/\[tid=\s*(\d+)\] stellaris_mt v1\.2\.0 initialized/g,'启动线程日志')[1]
        check(total[1]===baseTid,'启动时间与插件日志的线程不一致，检查是否为同一次启动')
        check(init>0&&+total[2]>=init,'启动耗时无效')
        const recalc=[...boot.matchAll(/Recalc cached data real time:\s+(\d+) ms/g)]
        const run=time.analyze(tsv)
        const first=time.serial(run.first)-1
        // Some builds omit the first day. Anchor both boundaries to the calendar.
        check(first%30<=1,'请从月初存档开始测量')
        const start=Math.floor(first/30)*30+60
        const days=run.samples.slice(start-first,start-first+180).map(x=>x.ms)
        check(days.length===180&&days.every(x=>x>0),'需要从月初起连续跑满 8 个月，建议跑到第 10 个月初')
        const boundaries=days.filter((_,i)=>i%30===29)
        const ordered=days.slice().sort((a,b)=>a-b)
        return {choice,allocator,threads,machine:machine[0],first,startup:+total[2]/1000,init:init/1000,
            recalc:recalc.length===1?Number(recalc[0][1]):null, seconds:sum(days)/1000,p99:ordered[Math.ceil(days.length*.99)-1],
            peak:ordered.at(-1), month:sum(boundaries)/boundaries.length,signature:days.join(',')}
    }
    const sum=a=>a.reduce((acc,n)=>acc+n,0)
    function compare(runs){
        check(runs.map(r=>r.choice).join('')==='ABBA','按 A、B、B、A 放入四轮结果')
        check(runs.every(r=>r.first===runs[0].first&&r.machine===runs[0].machine&&r.allocator===runs[0].allocator&&r.threads===runs[0].threads),'四轮起始日期、CPU、分配器和实际线程数须一致')
        check(new Set(runs.map(r=>r.signature)).size===4,'不能重复使用同一份计时')
        const mean=grp=>Object.fromEntries(['startup','init','seconds','p99','month'].map(k=>[k,sum(grp.map(r=>r[k]))/grp.length]))
        const aa=[runs[0],runs[3]],bb=[runs[1],runs[2]]
        const a=mean(aa),b=mean(bb)
        const gain=100*(a.seconds/b.seconds-1),saved=a.startup-b.startup
        const tailOk=b.p99<=a.p99*1.05&&b.month<=a.month*1.05&&Math.max(...bb.map(r=>r.peak))<=Math.max(...aa.map(r=>r.peak))*1.1
        const fasterBoot=saved>=a.startup*.05&&bb.every(r=>r.startup<Math.min(...aa.map(q=>q.startup)))
        const fasterSim=gain>=3&&bb.every(r=>r.seconds<Math.min(...aa.map(q=>q.seconds)))
        const safe=tailOk&&gain>=-3&&b.startup<=a.startup*1.03
        return {a,b,gain,saved,tailOk,fasterBoot,fasterSim,alternative:safe&&(fasterSim||fasterBoot)}
    }
    return {variant,measure,compare}
})()
if(typeof module!=='undefined')module.exports=BootSim
