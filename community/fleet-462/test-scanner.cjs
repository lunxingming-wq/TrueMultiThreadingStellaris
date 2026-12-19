'use strict'
const assert=require('node:assert/strict'),fs=require('node:fs'),z=require('node:zlib')
process.chdir(__dirname)
const {scan,unpack}=require('./scanner.js')
function zip(content,deflate=true){
 const data=Buffer.from(content),b=deflate?z.deflateRawSync(data):data
 const name=Buffer.from('gamestate'),l=Buffer.alloc(30),c=Buffer.alloc(46),e=Buffer.alloc(22)
 l.writeUInt32LE(0x04034b50);l.writeUInt16LE(20,4);l.writeUInt16LE(deflate?8:0,8)
 l.writeUInt32LE(z.crc32(data),14);l.writeUInt32LE(b.length,18);l.writeUInt32LE(data.length,22);l.writeUInt16LE(name.length,26)
 c.writeUInt32LE(0x02014b50);c.writeUInt16LE(20,4);l.copy(c,6,4,30)
 e.writeUInt32LE(0x06054b50);e.writeUInt16LE(1,8);e.writeUInt16LE(1,10);e.writeUInt32LE(c.length+name.length,12);e.writeUInt32LE(l.length+name.length+b.length,16)
 return Buffer.concat([l,name,b,c,name,e])
}
const fleet=(id,kind='science_ship',move='idle',survey='yes')=>'\t'+id+'=\n\t{\n\t\tship_class=shipclass_'+kind+'\n\t\tmovement_manager=\n\t\t{\n\t\t\tcoordinate=\n\t\t\t{\n\t\t\t\torigin=9\n\t\t\t}\n\t\t\tstate=move_'+move+'\n\t\t}\n\t\tcurrent_order=\n\t\t{\n\t\t\tautomate_fleet_order=\n\t\t\t{\n\t\t\t\tsettings_survey='+survey+'\n\t\t\t\tsettings_explore=yes\n\t\t\t}\n\t\t}\n\t}\n'
const sample='version="test"\ndate="2450.01.01"\nplayer=\n{\n\t{\n\t\tcountry=0\n\t}\n}\ncountry=\n{\n\t0=\n\t{\n\t\tfleets_manager=\n\t\t{\n\t\t\towned_fleets=\n\t\t\t{\n\t\t\t\tfleet=1\n\t\t\t\tfleet=3\n\t\t\t\tfleet=4\n\t\t\t\tfleet=5\n\t\t\t}\n\t\t}\n\t}\n}\ngalactic_object=\n{\n\t9=\n\t{\n\t\tname=\n\t\t{\n\t\t\tkey="<test>"\n\t\t}\n\t}\n}\nfleet=\n{\n'+fleet(1)+fleet(2)+fleet(3,'constructor')+fleet(4,'science_ship','active')+fleet(5,'science_ship','idle','no')+'}\n'
async function main(){
 const expected=[{id:'1',type:'科研船',system:'9',star:'<test>',path:'—',tags:['调查','探索']}]
 for(const deflate of [false,true]){
  const raw=zip(sample,deflate)
  assert.deepEqual(scan(await unpack(new Blob([raw]))).rows,expected)
  assert.deepEqual(scan(sample.replaceAll('\n','\r\n')).rows,expected)
  const corrupted=Buffer.from(raw);corrupted[39]^=1
  await assert.rejects(unpack(new Blob([corrupted])))
  await assert.rejects(unpack(new Blob([raw.subarray(1)])))
  const large=Buffer.from(raw);large.writeUInt32LE(256*1024*1024,large.length-22-46-9+24)
  await assert.rejects(unpack(new Blob([large])))
 }
 assert.throws(()=>scan(sample.replace('country=0','country=0\n\t\tcountry=1')))
 assert.throws(()=>scan(sample.replace('country=0','country=99')))
 assert.deepEqual(scan(sample.replace('fleet=1\n','fleet=33\n')).rows,[])
 assert.deepEqual(scan(sample.replace('automate_fleet_order=','move_order=')).rows,[])
 const work=sample.replace('shipclass_science_ship','shipclass_constructor').replaceAll('settings_survey=yes','construct_research_stations=yes')
 const query=scan(work)
 assert.equal(query.rows.length,2);assert.equal(query.clusters.length,1);assert.equal(query.clusters[0].count,2)
 assert.equal(scan(work.replace('construct_research_stations=yes','construct_mining_stations=yes')).clusters.length,0)
 assert.equal(scan(work.replace('origin=9','origin=7')).clusters.length,0)
 assert.equal(scan(work.replaceAll('origin=9','origin=4294967295')).clusters.length,0)
 assert.equal(scan(work.replaceAll('state=move_idle','state=move_active')).rows.length,0)
 console.log('PASS engineer groups, different tasks, different or unknown systems, movement')
 console.log('PASS synthetic ZIP stored/deflated, corruption, truncation, size limit, CRLF, owner, other country, moving ship, constructor, disabled survey, current order, multiplayer')
 if(process.argv.includes('--browser-fixture')){
  const html=fs.readFileSync('Survey-Check.html','utf8')
  const script=`<script>
(async()=>{
 const data=Uint8Array.from(atob('`+zip(work).toString('base64')+`'),c=>c.charCodeAt(0))
 const t=new DataTransfer();t.items.add(new File([data],'示例.sav'));picker.files=t.files;await picker.onchange()
 const ok=byId('found').children.length===2&&!byId('clusters').hidden&&byId('clusters').textContent.includes('2 支静止工程船队')&&byId('found').querySelector('td')?.textContent==='<test> · 9'&&document.querySelector('test')===null&&document.documentElement.scrollWidth<=innerWidth
 document.body.dataset.fixture=ok?'ok':'failed'
})()
</script>`
  fs.writeFileSync('browser.fixture.html',html.replace('</body>',script+'</body>'))
 }
}
main().catch(e=>{console.error(e);process.exitCode=1})
