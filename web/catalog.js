const groupNames={FM:'FM',PSG:'PSG',Wave:'Wavetable',PCM:'PCM',Noise:'Noise',Timer:'Timer'}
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
 dialog('Furnace Chip catalog',`<section class="catalog">
 <div class="row"><input id="findChip" placeholder="Search chips, instruments or sample formats"><select id="families" aria-label="Instrument type"><option value="">All instruments</option>${options(used)}</select><select id="formats" aria-label="Sample format"><option value="">All sample formats</option>${options(available)}</select></div>
 <div class="row cats">${['',...Object.keys(groupNames)].map(g=>`<button data-cat="${g}">${groupNames[g]||'All'}</button>`).join('')}<div class="spacer"></div><small id="catCount"></small></div>
 <div class="cabinet"><section id="matches"></section><article id="details"></article></div>
 <div class="row" style="margin-top:12px"><small>From Furnace ${esc(meta.version)} · chip configurations and native instrument definitions</small><div class="spacer"></div><button id="pickSystem" class="primary">Select chip</button></div></section>`)
 const list=$('#matches')
 function render(){
   const q=$('#findChip').value.trim().toLowerCase(),format=$('#formats').value, ins=$('#families').value
   const rows=systems.filter(s=>
     (!filter||s.capabilities?.includes(filter))&&(!format||s.sampleFormats?.includes(+format))&&(!ins||s.instrumentTypes?.includes(+ins))&&
     [s.name,s.description,formats(s),...(s.instrumentTypes||[]).map(i=>text(instrumentTypes,i))].join(' ').toLowerCase().includes(q))
   if(!rows.some(s=>s.id===selected))selected=rows[0]?.id
   document.querySelectorAll('[data-cat]').forEach(b=>b.classList.toggle('hot',b.dataset.cat===filter))
   $('#catCount').textContent=rows.length+' / '+systems.length+' configurations'
   list.innerHTML=rows.map(s=>`<button data-id="${s.id}" class="${s.id===selected?'active':''}"><div>${esc(s.name)}<small>${caps(s).join(' · ')} ${s.vgmCompatibility?' · compatible export':''}</small></div><small>${s.channels.length} ch</small></button>`).join('')||'<p>No matching chips</p>'
   $('#pickSystem').disabled=!rows.length
   const s=rows.find(s=>s.id===selected)
   $('#details').innerHTML=s?`<h2>${esc(s.name)}</h2><p>${caps(s).join(' · ')}　Minimum VGM ${(s.vgmVersion/256|0)+'.'+(s.vgmVersion%256).toString(16).padStart(2,'0')}</p>
   ${s.waveHeight?`<p>Wavetable　${s.waveWidth} points × ${s.waveHeight} levels</p>`:''}
   ${formats(s)?`<p>Native sample formats<br><span style="color:#9ee7cd">${esc(formats(s))}</span></p>`:''}
   ${s.vgmCompatibility?`<p style="color:#ffd18b">${esc(s.vgmCompatibility)}</p>`:''}
   ${Object.values(s.sampleCompatibility||{}).map(t=>`<p style="color:#ffd18b">${esc(t)}</p>`).join('')}
   <table><thead><tr><th>channels</th><th>Channel type</th><th>Primary instrument / Alternative</th></tr></thead><tbody>${s.channels.map(c=>`<tr><td>${esc(c.name)}</td><td>${esc(c.typeName||c.short)}</td><td>${esc([c.instrumentName,c.alternateName].filter(Boolean).join(' / ')||'—')}</td></tr>`).join('')}</tbody></table>
   <p>${esc(s.description||'')}</p>`:''
 }
 $('#findChip').oninput=render;$('#families').onchange=render;$('#formats').onchange=render
 document.querySelectorAll('[data-cat]').forEach(b=>b.onclick=()=>{filter=b.dataset.cat;render()})
 list.onclick=e=>{const b=e.target.closest('[data-id]');if(b){selected=+b.dataset.id;render()}}
 $('#pickSystem').onclick=()=>{close();select(selected)}
 render();list.querySelector('.active')?.scrollIntoView({block:'nearest'});$('#findChip').focus()
}
