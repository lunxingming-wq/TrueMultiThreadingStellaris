'use strict'
;(()=>{
 const by=id=>document.getElementById(id)
 const order=['A','B','B','A']
 const title=(c,i)=>(i+1)+' / '+c
 let revision=0
 function notify(text='',bad=false){by('notice').textContent=text;by('notice').classList.toggle('bad',bad)}
 function clear(){
   revision++
   by('run').disabled=false
   by('report').hidden=true
   by('data').replaceChildren()
   by('same').checked=false
   notify()
 }
 const pickers=order.map((choice,i)=>{
   const label=document.createElement('label')
   label.className='file'
   label.textContent='第 '+(i+1)+' 轮　'+choice+(choice==='A'?' · 插件分配':' · 系统分配')
   const input=document.createElement('input')
   input.type='file';input.multiple=true;input.accept='.tsv,.log';input.id='input'+i
   const tip=document.createElement('small')
   tip.textContent='time.log + stellaris_mt.log + 一份 TSV'
   input.onchange=()=>{clear();tip.textContent='已选 '+input.files.length+' 份文件'}
   label.append(input,tip)
   by('inputs').append(label)
   return input
 })
 function reset(){
   clear()
   for(const file of pickers){file.value='';file.nextSibling.textContent='time.log + stellaris_mt.log + 一份 TSV'}
   by('warn').textContent=by('alloc').value==='1'?
      '开启时曾在加载期出现闪退，原因未确认。建议优先用关闭组。':
      '两组均使用游戏原分配器。若当前使用其他设置，先备份再测试。'
 }
 function download(choice) {
   const ini=BootSim.variant(templates[by('alloc').value],choice)
   const url=URL.createObjectURL(new Blob([ini],{type:'application/octet-stream'}))
   const link=document.createElement('a')
   link.href=url;link.download='TMTS-120-'+choice+'-alloc'+by('alloc').value+'.ini'
   document.body.append(link);link.click();link.remove()
   setTimeout(()=>URL.revokeObjectURL(url),2000)
 }
 async function loadGroup(input,i,alloc){
    const files=[...input.files]
    const select=(ext,limit)=>{
      const items=files.filter(f=>ext.test(f.name))
      if(items.length!==1||!items[0].size||items[0].size>limit*1024*1024)throw new Error('需要有效的 time.log、stellaris_mt.log 和一份 TSV。')
      return items[0]
    }
    try{
      if(files.length!==3)throw new Error('每轮需要三份文件。')
      const inputs=[select(/^stellaris_mt\.log$/i,8),select(/^time\.log$/i,2),select(/\.tsv$/i,16)]
      const [plugin,boot,game]=await Promise.all(inputs.map(f=>f.text()))
      return BootSim.measure(plugin,boot,game,order[i],alloc)
    }catch(e){throw new Error('第 '+(i+1)+' 轮 · '+e.message)}
 }
 function render(runs,r){
    function row(label,o){
      const tr=document.createElement('tr')
      for(const text of [label,o.startup.toFixed(2),o.init.toFixed(2),o.seconds.toFixed(2),o.month.toFixed(1),o.p99.toFixed(1)]){
        const td=document.createElement('td')
        td.textContent=text;tr.append(td)
      }
      by('data').append(tr)
    }
    by('data').replaceChildren()
    runs.forEach((run,i)=>row(title(run.choice,i),run))
    row('A 平均',r.a);row('B 平均',r.b)
    by('stats').textContent='自动 '+runs[0].threads+' 线程。B 每次启动平均'+(r.saved>=0?'少用':'多用')+
      Math.abs(r.saved).toFixed(2)+' 秒，平均过天速度'+(r.gain>=0?'提高':'降低')+Math.abs(r.gain).toFixed(1)+'%。'+
      (r.fasterBoot?'启动优势通过复测筛选。':'启动优势未通过筛选。')+ (r.fasterSim?'推进优势通过复测筛选。':'推进优势未通过筛选。')+ (r.tailOk?'':'B 的慢日或跨月耗时超出筛选范围。')
    by('verdict').textContent=r.alternative?'B 值得复测，请再核对画面停顿。':'建议保留 A，现有数据不足以推荐切换。'
    by('report').hidden=false
 }
 by('alloc').onchange=reset;by('reset').onclick=reset
 by('a').onclick=()=>download('A');by('b').onclick=()=>download('B')
 by('same').onchange=()=>{if(!by('same').checked)clear()}
 by('run').onclick=async()=>{
    if(!by('same').checked)return notify('请先确认四轮条件和文件是否一致。',true)
    const rev=++revision
    by('report').hidden=true;by('run').disabled=true;notify('正在核对文件…')
    try{
      const data=[]
      for(let i=0;i<4;i++){
        data.push(await loadGroup(pickers[i],i,Number(by('alloc').value)))
        if(rev!==revision)return
      }
      render(data,BootSim.compare(data));notify()
    }catch(e){if(rev===revision)notify(e.message,true)}
    finally{if(rev===revision)by('run').disabled=false}
 }
 reset()
})()