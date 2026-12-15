'use strict'
;(() => {
    const by = id=>document.getElementById(id)
    const labels = {A:'自动基准', R:'缩小渲染池', D:'缩小每日结算池', B:'同时缩小两类池'}
    let plans = [], chosen = null, revision = 0
    const template = ()=>({'400':'G','401':'I','300':'E','301':'F'})[by('hz').value+by('alloc').value]
    function note(id, text='',error=false) {
        by(id).textContent = text
        by(id).classList.toggle('error',error)
    }
    function invalidate() {
        revision++
        chosen = null
        by('result').hidden = true
        by('rows').replaceChildren()
        by('same').checked = false
        note('notice')
    }
    function clearPlan() {
        invalidate()
        plans=[]
        by('active').hidden=true
        by('placeholder').hidden=false
        by('placeholder').textContent='导入日志后即可下载候选配置，再分组选择计时文件。'
        by('trials').replaceChildren()
        note('machine')
    }
    function showBase() {
        clearPlan()
        by('log').value=''
        const letter = template()
        by('baseHint').textContent='对应社区 '+letter+' 方案。'+
            (by('alloc').value==='1'?'此前有过启动闪退，原因未确定。出现异常请先使用关闭分配器的配置。':'如需比较分配器，另开一组测试，每组保持同一设置。')
        by('baseDownload').textContent='下载 '+letter+' · 自动调度 INI'
    }
    function download(plan) {
        const content=MultiCore.configure(templates[template()],plan)
        const url=URL.createObjectURL(new Blob([content],{type:'application/octet-stream'}))
        const link=document.createElement('a')
        link.download='stellaris_mt.ini'
        link.href=url
        document.body.append(link)
        link.click()
        link.remove()
        setTimeout(()=>URL.revokeObjectURL(url),3000)
    }
    function elem(tag, text) {
        const el=document.createElement(tag)
        if(text)el.textContent=text
        return el
    }
    function fillCards() {
        by('trials').replaceChildren()
        for(const plan of plans) {
            const card=elem('div')
            card.className='panel'
            const title=elem('div')
            title.className='row'
            const btn=elem('button','下载 INI')
            btn.type='button'
            btn.setAttribute('aria-label','下载'+labels[plan.id])
            btn.addEventListener('click',()=>download(plan))
            title.append(elem('strong',labels[plan.id]),btn)
            const pools=elem('small','每日 '+plan.pools.slice(0,3).join(' / ')+'　渲染 '+plan.pools[3])
            const file=elem('input')
            file.type='file'
            file.multiple=true
            file.accept='.tsv,.txt'
            file.id='load'+plan.id
            file.setAttribute('aria-label',labels[plan.id]+'计时 TSV')
            file.addEventListener('change',()=>{invalidate();note('notice','计时已更新。确认各组设置后重新勾选下方选项。')})
            card.append(title,pools,file)
            by('trials').append(card)
        }
    }
    async function loadLog(){
        clearPlan()
        const mark=revision, file=by('log').files[0]
        if(!file)return
        try{
            if(file.size>8*1024*1024) throw new Error('启动日志最大 8 MiB。')
            const log=MultiCore.readLog(await file.text())
            if(mark!==revision)return
            if(log.hz!==Number(by('hz').value) || log.allocator!==Boolean(Number(by('alloc').value)))
                throw new Error('日志里的快进限制或分配器与起点不同。请核对日志、INI 和当前选择。')
            plans=MultiCore.plan(log)
            const desc=log.physical+' 个物理核心 · '+log.logical+' 个逻辑处理器 · 自动调度 '+log.workers+' 线程'
            if(plans.length<2) {
                by('placeholder').textContent='辅助线程池已经很小，建议保留自动配置。'
                note('machine',desc)
                return
            }
            note('machine',desc+'。可比较 '+(plans.length-1)+' 个候选。')
            by('placeholder').hidden=true
            by('active').hidden=false
            fillCards()
        }catch(e){if(mark===revision)note('machine',e.message,true)}
    }
    function render(data){
        const largest=Math.max(...data.rows.map(r=>r.seconds))
        const rows=by('rows')
        rows.replaceChildren()
        for(const row of data.rows){
            const tr=elem('tr')
            if(row.id===data.best)tr.className='best'
            const duration=elem('td',row.seconds.toFixed(2)+' s')
            const meter=elem('span')
            meter.className='meter'
            meter.style.width=(row.seconds/largest*100)+'%'
            duration.append(meter)
            tr.append(elem('td',labels[row.id]),duration,
                elem('td',row.id==='A'?'基准':(row.gain>0?'+':'')+row.gain.toFixed(1)+'%'))
            for(const key of ['p99','month','peak'])tr.append(elem('td',Math.round(row[key])+' ms'))
            rows.append(tr)
        }
        note('notice',data.start+' 至 '+data.end+' · '+data.days+' 天 · 每组 '+data.rounds+' 轮')
        by('decision').textContent=data.best==='A'?'没有候选同时通过提速和长耗时筛选。建议保留自动配置。':
            '建议复测「'+labels[data.best]+'」。在其他存档里也检查一下快进和画面更新。'
        const winner=data.rows.find(r=>r.id===data.best)
        const fraction=100*winner.month*(data.days/30)/(1000*winner.seconds)
        const last=winner.lastStep===null?'':'其中最后一个模拟步平均 '+Math.round(winner.lastStep)+' ms，占跨月用时的 '+(100*winner.lastStep/winner.month).toFixed(1)+'%。'
        by('month-detail').textContent='所选方案每次跨月平均 '+Math.round(winner.month)+' ms，跨月日合计占本段用时的 '+fraction.toFixed(1)+'%。'+last+' 跨月耗时并不代表屏幕冻结了相同时间。'
        chosen=plans.find(p=>p.id===data.best)
        by('result').hidden=false
    }
    async function compare(){
        if(!by('same').checked){note('notice','请先核对并勾选相同测试条件。',true);return}
        const current=++revision
        chosen=null
        by('result').hidden=true
        note('notice','正在核对日期与计时…')
        try{
            const groups={}
            let size=0
            for(const plan of plans){
                const files=Array.from(by('load'+plan.id).files)
                if(!files.length)continue
                if(files.length>10) throw new Error('每组最多 10 轮。')
                const runs=[]
                for(const file of files){
                    size+=file.size
                    if(file.size>16*1024*1024 || size>96*1024*1024) throw new Error('每份计时最多 16 MiB，合计最多 96 MiB。')
                    const text=await file.text()
                    if(current!==revision)return
                    try { runs.push(MultiCore.readTiming(text)) }
                    catch(e){throw new Error(labels[plan.id]+' 第 '+(runs.length+1)+' 份 · '+e.message)}
                }
                groups[plan.id]=runs
            }
            render(MultiCore.compare(groups))
        }catch(e){if(current===revision)note('notice',e.message,true)}
    }
    by('hz').onchange=showBase
    by('alloc').onchange=showBase
    by('baseDownload').onclick=()=>download({changes:[]})
    by('log').onchange=loadLog
    by('compare').onclick=compare
    by('winner').onclick=()=>{if(chosen)download(chosen)}
    by('reset').onclick=()=>{invalidate();fillCards()}
    by('same').onchange=()=>{if(!by('same').checked)invalidate()}
    showBase()
})()
