'use strict'
// Browser and Node share the same decoder. Only the gamestate member is read.
const surveyReader=(()=>{
 const limit=192*1024*1024,archLimit=128*1024*1024
 const text=b=>new TextDecoder('utf-8',{fatal:true}).decode(b)
 function check(v,msg){if(!v)throw new Error(msg)}
 function crc32(data){
  const table=new Uint32Array(256)
  for(let i=0;i<256;i++){
   let d=i
   for(let j=0;j<8;j++)d=d&1?0xedb88320^(d>>>1):d>>>1
   table[i]=d
  }
  let x=0xffffffff
  for(let i=0;i<data.length;i++)x=(x>>>8)^table[(x^data[i])&255]
  return (x^0xffffffff)>>>0
 }
 async function unpack(blob){
  check(blob.size>21&&blob.size<=archLimit,'请选择 128 MiB 以内的压缩 .sav 存档。')
  const a=new Uint8Array(await blob.arrayBuffer()),v=new DataView(a.buffer)
  const u16=k=>v.getUint16(k,true),u32=k=>v.getUint32(k,true)
  let end=a.length-22
  for(;end>=Math.max(0,a.length-65557);end--)if(u32(end)===0x06054b50&&end+22+u16(end+20)===a.length)break
  check(end>=Math.max(0,a.length-65557)&&u16(end+4)===0&&u16(end+6)===0&&u16(end+8)===u16(end+10),'无法识别存档。仅支持常规单卷 ZIP 格式。')
  let p=u32(end+16),target=null
  const n=u16(end+10)
  check(n<=256&&p+u32(end+12)===end,'不支持此存档目录或 ZIP64 格式。')
  for(let i=0;i<n;i++){
   check(p+46<=end&&u32(p)===0x02014b50,'压缩目录损坏。')
   const len=u16(p+28),next=p+46+len+u16(p+30)+u16(p+32)
   check(next<=end,'目录长度异常。')
   if(text(a.subarray(p+46,p+46+len))==='gamestate'){
    check(!target,'发现多个 gamestate，未处理。')
    target={local:u32(p+42),flags:u16(p+8),method:u16(p+10),crc:u32(p+16),size:u32(p+24),length:u32(p+20)}
   }
   p=next
  }
  check(p===end&&target,'没有找到 gamestate。')
  const {local:l,flags,method,crc,size,length}=target
  check(!(flags&1)&&(method===0||method===8)&&size<=limit&&size>0,'存档加密、压缩算法不支持或解压数据超过 192 MiB。')
  check(l+30<=a.length&&u32(l)===0x04034b50&&u16(l+8)===method&&u16(l+6)===flags,'档案头损坏。')
  const pos=l+30+u16(l+26)+u16(l+28)
  check(pos+length<=u32(end+16)&&text(a.subarray(l+30,l+30+u16(l+26)))==='gamestate','存档位置无效。')
  let data=a.subarray(pos,pos+length)
  if(method===8){
   check(typeof DecompressionStream==='function','请用支持本地解压的浏览器打开。')
   const reader=new Blob([data]).stream().pipeThrough(new DecompressionStream('deflate-raw')).getReader()
   let off=0
   data=new Uint8Array(size)
   while(true){
    const {value,done}=await reader.read()
    if(done)break
    if(value.length>size-off){await reader.cancel();throw new Error('实际数据超过声明长度。')}
    data.set(value,off);off+=value.length
   }
   check(off===size,'存档数据截断。')
  }
  check(data.length===size&&crc32(data)===crc,'存档数据校验失败。')
  return text(data)
 }
 function section(s,key){
  const token='\n'+key+'=\n{\n',a=s.indexOf(token),b=s.indexOf('\n}',a+token.length)
  check(a>=0&&b>a,'缺少 '+key+'。仅识别 4.6.2 风格的分行文本存档。')
  return s.slice(a+token.length-1,b+1)
 }
 function* entries(s){
  let i=0
  while((i=s.indexOf('\n\t',i))>=0){
   i+=2
   if(s.charCodeAt(i)<48||s.charCodeAt(i)>57)continue
   const t=s.indexOf('=',i)
   if(t<i||t-i>12||!s.startsWith('=\n\t{\n',t)||!/^\d+$/.test(s.slice(i,t)))continue
   const e=s.indexOf('\n\t}\n',t+4)
   check(e>0,'读取编号条目时遇到未闭合的数据。')
   yield [s.slice(i,t),s.slice(t+4,e+3)]
   i=e+2
  }
 }
 function scan(input){
  const s=input.includes('\r')?input.replaceAll('\r\n','\n'):input
  const date=s.slice(0,10000).match(/^date="(\d+\.\d+\.\d+)"$/m)?.[1]
  check(date,'无法识别存档日期。')
  const players=[...section(s,'player').matchAll(/^\s*country=(\d+)$/gm)].map(m=>m[1])
  check(players.length===1,'只支持单人存档，无法确定唯一玩家国家。')
  const owned=new Set,stars=new Map()
  for(const [id,c] of entries(section(s,'country')))if(id===players[0]){
   const a=c.indexOf('\n\t\t\towned_fleets=\n\t\t\t{'),b=c.indexOf('\n\t\t\t}',a+1)
   check(a>=0&&b>a,'缺少玩家舰队归属记录。')
   for(const f of c.slice(a,b).matchAll(/^\s*fleet=(\d+)$/gm))owned.add(f[1])
  }
  check(owned.size>0,'没有识别到玩家舰队。')
  for(const [id,g] of entries(section(s,'galactic_object'))){
   const name=g.match(/\n\t\tname=\n\t\t\{\n\t\t\tkey="([^"\n]{1,100})"/)?.[1]
   if(name)stars.set(id,name)
  }
  const rows=[];let recognized=0,sciences=0,builders=0
  for(const [id,f] of entries(section(s,'fleet'))){
   if(!owned.has(id))continue
   recognized++
   const cls=f.match(/\n\t\tship_class=shipclass_(science_ship|constructor)\n/)?.[1]
   if(!cls)continue
   const builder=cls==='constructor'
   if(builder)builders++;else sciences++
   const a=f.indexOf('\n\t\tcurrent_order=\n\t\t{\n\t\t\tautomate_fleet_order=\n\t\t\t{')
   if(a<0)continue
   const b=f.indexOf('\n\t\t}',a+1)
   check(b>a,'自动命令结构异常。')
   const order=f.slice(a,b)
   if(builder?!/\n\t\t\t\tconstruct_(mining_stations|research_stations|observation_posts)=yes\n/.test(order):!order.includes('\n\t\t\t\tsettings_survey=yes\n'))continue
   const start=f.indexOf('\n\t\tmovement_manager=\n\t\t{'),stop=f.indexOf('\n\t\t}',start+1)
   if(start<0||stop<=start)continue
   const movement=f.slice(start,stop+1)
   if(!movement.includes('\n\t\t\tstate=move_idle\n'))continue
   const system=movement.match(/\n\t\t\tcoordinate=\n\t\t\t\{[^{}]*?\n\t\t\t\torigin=(\d+)/)?.[1]||'?'
   const path=movement.match(/\n\t\t\tpath=\n\t\t\t\{[^{}]*?\bdate=\s*"(\d+\.\d+\.\d+)"/)?.[1]||'—'
   const tags=[['construct_mining_stations','采矿站'],['construct_research_stations','研究站'],['construct_observation_posts','观测站'],['settings_survey','调查'],['settings_explore','探索'],['settings_anomalies','异常'],['settings_digsites','考古'],['settings_astral_rifts','裂隙'],['do_special_projects','特殊项目'],['settings_gravity_snares','引力陷阱']].filter(([k])=>order.includes('\n\t\t\t\t'+k+'=yes\n')).map(x=>x[1])
   rows.push({id,type:builder?'工程船':'科研船',system,star:stars.get(system)||'未知',path,tags})
  }
  check(recognized>0,'未找到匹配玩家的舰队记录。')
  const seen=new Map()
  for(const row of rows)if(row.type==='工程船'&&row.system!=='?'&&row.system!=='4294967295'){
   const key=row.system+'-'+row.tags.join('|')
   if(!seen.has(key))seen.set(key,{system:row.system,star:row.star,tags:row.tags,count:0})
   seen.get(key).count++
  }
  const clusters=[...seen.values()].filter(g=>g.count>=2).sort((a,b)=>b.count-a.count)
  return {date,sciences,builders,owned:owned.size,recognized,clusters,rows:rows.sort((a,b)=>
   Number(a.type==='科研船')-Number(b.type==='科研船')||Number(a.system)-Number(b.system)||Number(a.id)-Number(b.id))}
 }
 return {unpack,scan}
})()
if(typeof module!=='undefined')module.exports=surveyReader
