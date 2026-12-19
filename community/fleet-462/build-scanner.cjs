'use strict'
const fs=require('node:fs')
process.chdir(__dirname)
const api=fs.readFileSync('scanner.js','utf8').trimEnd()
if(/<\/script/i.test(api))throw Error('Unexpected script closing tag')
const page=`<!DOCTYPE html>
<html lang="zh-CN"><head><meta charset="utf-8">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; base-uri 'none'; form-action 'none'; connect-src 'none'">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>舰队自动任务检查器 · 群星</title>
<style>
[hidden]{display:none!important}*{box-sizing:border-box}body{margin:0;background:#09131d;color:#e9f1f7;font:16px/1.7 system-ui,'Microsoft YaHei',sans-serif;font-variant-numeric:tabular-nums}
main{width:min(1030px,91%);margin:auto;padding:31px 0 52px}header,footer,.flex{display:flex;align-items:center;justify-content:space-between;gap:14px;flex-wrap:wrap}header{border-bottom:1px solid #294150;padding-bottom:18px;font-size:13px;letter-spacing:.08em}.brand{font-weight:750;display:flex;align-items:center;gap:13px}svg,.ok,summary{color:#77e2d0}.ok{font-size:14px;letter-spacing:0}h1{font-size:clamp(27px,4vw,40px);line-height:1.23;letter-spacing:-.02em;margin:39px 0 13px}h2{font-size:21px;line-height:1.4;margin:0 0 12px}p{margin:8px 0 14px;color:#b9cdda}section,details{border:1px solid #2b4657;background:#0f2030;border-radius:14px;margin:21px 0 0;padding:24px}section.load{background:#102638;border-color:#35556b}
button{font:inherit;font-weight:680;cursor:pointer;background:#78e5d1;color:#09202b;border:none;border-radius:7px;padding:11px 20px}button:disabled{opacity:.65;cursor:wait}button:hover{background:#a0f6e4}button:focus-visible,summary:focus-visible{outline:3px solid #ffd988;outline-offset:5px}small,footer{color:#a6bfce;font-size:14px}#status{font-size:15px;margin:15px 0 0;color:#c6dae5;overflow-wrap:anywhere}#status.bad{color:#ffd28a}#clear{color:#d0e2ed;background:transparent;border:1px solid #456070;font-size:14px;padding:5px 12px}#clear:hover{background:#263e51}code{overflow-wrap:anywhere}strong{color:#ffda94}summary{cursor:pointer;font-weight:650}details{padding:18px 24px}li{margin:6px 0;color:#c6d7e0}ol{margin:10px 0 0;padding-left:22px}
#stats{color:#8fe4d6;font-weight:600}.scroll{overflow:auto}table{width:100%;border-collapse:collapse;font-size:15px;text-align:left}th,td{padding:11px 10px;border-bottom:1px solid #294457}th{color:#9ec2d9;font-size:14px;white-space:nowrap}td{overflow-wrap:anywhere}td:first-child{font-weight:670;color:#89e4d7}td:nth-child(2),td:nth-child(3),td:nth-child(4){white-space:nowrap}footer{margin-top:27px}#clusters{background:#173445;color:#b9f2e9;padding:12px 15px;border-left:3px solid #6adda9;margin-bottom:14px;overflow-wrap:anywhere}#clusters div{margin-bottom:4px}#result p:last-child{margin-bottom:0}#result h2{margin:0}.fine{font-size:14px;color:#aac3d4}
@media(max-width:630px){section,details{padding:16px}main{padding-top:20px}h1{margin-top:28px}header{gap:7px}table,tbody,tr,td{display:block}thead{display:none}tr{border-bottom:1px solid #355164;padding:8px 0}td{border:0;padding:3px 0;display:grid;grid-template-columns:95px 1fr;gap:6px}td:before{content:attr(data-field);color:#a4bdd0;font-weight:450;font-size:14px}}
</style></head><body>
<main>
<header><div class="brand"><svg aria-hidden="true" width="35" height="33" viewBox="0 0 40 38" fill="none" stroke="currentColor" stroke-width="1.5"><circle cx="20" cy="19" r="13"/><ellipse cx="20" cy="19" rx="21" ry="6" transform="rotate(-37 20 19)"/><circle cx="20" cy="19" r="3" fill="currentColor"/></svg>STELLARIS　/　MULTICORE</div><span class="ok">离线运行　·　存档只读</span></header>
<h1>舰队自动任务检查器</h1>
<p>找出处于静止状态、仍在自动建造或调查的船队。优先核对停在同一星系、任务设置相近的工程船。</p>
<section class="load">
<div class="flex"><button id="choose" type="button">选择 .sav 存档</button><small>仅支持单人文本存档　·　按 4.6.2 格式读取</small></div>
<input hidden id="file" type="file" accept=".sav">
<p id="status" role="status" aria-live="polite">文件只在本页读取。页面不会上传存档、写入游戏或保存你的选择。</p>
</section>
<section id="result" hidden>
<div class="flex"><h2 id="count"></h2><button id="clear" type="button">清除结果</button></div>
<p id="stats"></p><div id="clusters" hidden></div><div class="scroll"><table><thead><tr><th>星系 · 编号</th><th>船队类型</th><th>舰队编号</th><th>路径记录日期</th><th>已识别的自动任务</th></tr></thead><tbody id="found"></tbody></table></div>
<p class="fine" id="help">显示存档中的星系名称或内部名称，可能和中文译名不同。路径日期来自移动记录，不能据此计算闲置时长。未列出的舰队仍可能有其他自动任务。</p>
</section>
<section><h2>如何确认是否值得关</h2><ol>
<li>在游戏里另存一份副本，按星系核对船队。刚结束移动、等待通行或仍需处理异常的船可以保留自动化。</li>
<li>同一星系有多支静止的工程船队时，可以先保留一支自动建造，暂停其余确实闲置的船。<strong>这会改变游戏行为，可能减慢新空间站建设，或暂停特殊项目、探索和异常研究。</strong></li>
<li>同一存档、同一视角和速度各跑一段，分别看过天时间和长卡顿。需要继续工作时重新开启自动化，或读回原存档。</li></ol></section>
<details><summary>存档位置和识别限制</summary>
<p>Windows 本地存档常在文档下的 <code>Paradox Interactive\\Stellaris\\save games</code>。选择一份已经写完的存档。</p>
<p>只列出玩家所属且移动状态为静止的自动建站工程船队和自动调查科研船队。提示按星系和表内识别的设置分组。相同设置不代表重复计算或空闲，船队仍可能在施工、等待通行或执行其他任务。结果只反映存档瞬间，无法识别每次寻标的具体船只、是否找到了目标或实际耗时。</p>
<p>常规 ZIP 存档上限 128 MiB，解压后的 gamestate 上限 192 MiB。浏览器需要支持本地 Deflate 解压。解析不兼容时保持原存档不变。</p></details>
<footer><span>本地检查器　·　v0.2</span><span>验证平台　i5-13490F / 32 GB / RTX 3060</span></footer>
</main><script>
`+api+`
const byId=k=>document.getElementById(k),statusLine=byId('status'),picker=byId('file'),choose=byId('choose'),res=byId('result')
const initial=statusLine.textContent
function reset(){
 res.hidden=true
 byId('found').replaceChildren();byId('clusters').replaceChildren();byId('clusters').hidden=true
 byId('count').textContent=byId('stats').textContent=''
 picker.value='';statusLine.className='';statusLine.textContent=initial
}
choose.onclick=()=>picker.click()
byId('clear').onclick=()=>{reset();choose.focus()}
picker.onchange=async()=>{
 const file=picker.files[0]
 if(!file)return
 reset();choose.disabled=true;statusLine.textContent='正在本机解压并检查舰队记录…'
 try{
  const r=surveyReader.scan(await surveyReader.unpack(file))
  const labels=[...document.querySelectorAll('th')].map(x=>x.textContent)
  for(const row of r.rows){
   const tr=document.createElement('tr')
   const fields=[row.star+' · '+row.system,row.type,row.id,row.path,row.tags.join('、')||'无其他已识别任务']
   fields.forEach((s,i)=>{const td=document.createElement('td');td.dataset.field=labels[i];td.textContent=s;tr.append(td)})
   byId('found').append(tr)
  }
  byId('count').textContent=r.rows.length?'有 '+r.rows.length+' 支船队值得核对':'没有找到符合条件的船队'
  byId('stats').textContent='存档日期 '+r.date+'　·　符合条件的工程船队 '+r.rows.filter(x=>x.type==='工程船').length+' / '+r.builders+'　·　科研船队 '+r.rows.filter(x=>x.type==='科研船').length+' / '+r.sciences+(r.recognized===r.owned?'':'　·　部分舰队未匹配')
  for(const g of r.clusters){
   const msg=document.createElement('div')
   msg.textContent=g.star+' · '+g.system+'　'+g.count+' 支静止工程船队开启了相同的已识别任务。请先确认是否有在建项目。'
   byId('clusters').append(msg)
  }
  byId('clusters').hidden=!r.clusters.length
  document.querySelector('table').hidden=r.rows.length===0
  statusLine.textContent='已读取 '+file.name
  res.hidden=false
 }catch(e){
  statusLine.className='bad'
  statusLine.textContent='未能读取。'+(e.name==='Error'?e.message:'请检查存档内容和浏览器的本地解压支持。')
 }finally{choose.disabled=false}
}
</script></body></html>
`
fs.writeFileSync('Survey-Check.html',page)
