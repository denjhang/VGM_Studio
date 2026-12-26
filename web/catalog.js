const groupNames={FM:'FM',PSG:'PSG',Wave:'波表',PCM:'PCM',Noise:'噪声',Timer:'计时器'}
export function catalog(meta,initialId,select,{dialog,close,esc}){
 const {systems,sampleFormats=[],instrumentTypes=[]}=meta
 const $=s=>document.querySelector(s)
 const text=(a,id)=>a.find(v=>v.id===id)?.name
 const formats=s=>(s.sampleFormats||[]).map(i=>text(sampleFormats,i)).join(' · ')
 const caps=s=>(s.capabilities||[]).map(k=>groupNames[k]||k)
 const options=rows=>rows.map(row=>`<option value="${row.id}">${esc(row.name)}</option>`).join('')
 const used=instrumentTypes.filter(v=>systems.some(s=>s.instrumentTypes?.includes(v.id)))
 const available=sampleFormats.filter(v=>systems.some(s=>s.sampleFormats?.includes(v.id)))
 let selected=initialId,filter=''
 dialog('Furnace 音源目录',`<section class="catalog">
 <div class="row"><input id="findChip" placeholder="搜索芯片名、乐器或采样编码"><select id="families" aria-label="乐器类别"><option value="">全部乐器</option>${options(used)}</select><select id="formats" aria-label="采样编码"><option value="">全部采样格式</option>${options(available)}</select></div>
 <div class="row cats">${['',...Object.keys(groupNames)].map(g=>`<button data-cat="${g}">${groupNames[g]||'全部'}</button>`).join('')}<div class="spacer"></div><small id="catCount"></small></div>
 <div class="cabinet"><section id="matches"></section><article id="details"></article></div>
 <div class="row" style="margin-top:12px"><small>来自 Furnace ${esc(meta.version)} · 芯片配置与原生乐器定义</small><div class="spacer"></div><button id="pickSystem" class="primary">选择此音源</button></div></section>`)
 const list=$('#matches')
 function render(){
   const q=$('#findChip').value.trim().toLowerCase(),format=$('#formats').value, ins=$('#families').value
   const rows=systems.filter(s=>
     (!filter||s.capabilities?.includes(filter))&&(!format||s.sampleFormats?.includes(+format))&&(!ins||s.instrumentTypes?.includes(+ins))&&
     [s.name,s.description,formats(s),...(s.instrumentTypes||[]).map(i=>text(instrumentTypes,i))].join(' ').toLowerCase().includes(q))
   if(!rows.some(s=>s.id===selected))selected=rows[0]?.id
   document.querySelectorAll('[data-cat]').forEach(b=>b.classList.toggle('hot',b.dataset.cat===filter))
   $('#catCount').textContent=rows.length+' / '+systems.length+' 种配置'
   list.innerHTML=rows.map(s=>`<button data-id="${s.id}" class="${s.id===selected?'active':''}"><div>${esc(s.name)}<small>${caps(s).join(' · ')} ${s.vgmCompatibility?' · 兼容导出':''}</small></div><small>${s.channels.length} ch</small></button>`).join('')||'<p>无符合条件的芯片</p>'
   $('#pickSystem').disabled=!rows.length
   const s=rows.find(s=>s.id===selected)
   $('#details').innerHTML=s?`<h2>${esc(s.name)}</h2><p>${caps(s).join(' · ')}　最低 VGM ${(s.vgmVersion/256|0)+'.'+(s.vgmVersion%256).toString(16).padStart(2,'0')}</p>
   ${s.waveHeight?`<p>波表　${s.waveWidth} 点 × ${s.waveHeight} 级</p>`:''}
   ${formats(s)?`<p>原生采样编码<br><span style="color:#9ee7cd">${esc(formats(s))}</span></p>`:''}
   ${s.vgmCompatibility?`<p style="color:#ffd18b">${esc(s.vgmCompatibility)}</p>`:''}
   ${Object.values(s.sampleCompatibility||{}).map(t=>`<p style="color:#ffd18b">${esc(t)}</p>`).join('')}
   <table><thead><tr><th>声部</th><th>通道类型</th><th>主乐器 / 备选</th></tr></thead><tbody>${s.channels.map(c=>`<tr><td>${esc(c.name)}</td><td>${esc(c.typeName||c.short)}</td><td>${esc([c.instrumentName,c.alternateName].filter(Boolean).join(' / ')||'—')}</td></tr>`).join('')}</tbody></table>
   <p>${esc(s.description||'')}</p>`:''
 }
 $('#findChip').oninput=render;$('#families').onchange=render;$('#formats').onchange=render
 document.querySelectorAll('[data-cat]').forEach(b=>b.onclick=()=>{filter=b.dataset.cat;render()})
 list.onclick=e=>{const b=e.target.closest('[data-id]');if(b){selected=+b.dataset.id;render()}}
 $('#pickSystem').onclick=()=>{close();select(selected)}
 render();list.querySelector('.active')?.scrollIntoView({block:'nearest'});$('#findChip').focus()
}
