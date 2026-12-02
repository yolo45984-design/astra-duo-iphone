'use strict';
// Astra Duo iPhone — bibliothèque. Même logique que l'édition Android,
// sans les moteurs PS3, Wii U et Switch, absents sur iPhone.
let db={games:[],busy:false},filter='all',system='all',chosen=null,toastTimer;
const $=s=>document.querySelector(s),$$=s=>[...document.querySelectorAll(s)];
function post(action,payload={}){if(window.Astra)Astra.post(action,JSON.stringify(payload));}
function escapeText(x){return String(x).replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));}
const consoleNames={ds:'Nintendo DS','3ds':'Nintendo 3DS',gb:'Game Boy',gbc:'Game Boy Color',gba:'Game Boy Advance',gc:'GameCube',gbfamily:'Game Boy / Color / Advance'};
function systemName(x){return consoleNames[x]||x;}
function matchesConsole(g,s){return s==='gbfamily'?['gb','gbc','gba'].includes(g.system):!consoleNames[s]||g.system===s;}
function size(n){if(n<0)return 'Fichier local';return n>=1073741824?(n/1073741824).toFixed(1)+' Go':Math.max(1,Math.round(n/1048576))+' Mo';}
function hue(id){const n=parseInt(String(id).slice(0,2),16);return 240+(isNaN(n)?0:n)%100;}
window.receiveLibrary=data=>{db=data;render();};
window.notice=message=>{clearTimeout(toastTimer);$('#toast').textContent=message;$('#toast').hidden=false;toastTimer=setTimeout(()=>$('#toast').hidden=true,8500);};
window.importProgress=text=>{$('#progress').textContent=text;$('#progress').hidden=!text;};
function initials(title){return title.split(/\s+/).filter(Boolean).map(s=>s[0]).slice(0,2).join('');}
function render(){
 $('#deviceName').textContent=db.deviceName||'iPhone 18 Pro Max';
 $('#jitStatus').textContent=db.jitStatus||'État inconnu.';
 $('.jit-item').classList.toggle('jit-on',!!db.jit);
 const query=$('#search').value.toLocaleLowerCase('fr');
 let games=db.games.filter(g=>matchesConsole(g,system)&&matchesConsole(g,filter)&&(filter!=='favorites'||g.favorite)&&g.title.toLocaleLowerCase('fr').includes(query));
 games.sort((a,b)=>filter==='recent'?(b.lastPlayed||0)-(a.lastPlayed||0):a.title.localeCompare(b.title,'fr',{numeric:true}));
 if(filter==='recent')games=games.filter(g=>g.lastPlayed);
 $('#listTitle').textContent=({all:'Tes jeux',recent:'Joués récemment',favorites:'Tes favoris'}[filter]||systemName(filter));
 $('#count').textContent=games.length?games.length+' jeu'+(games.length>1?'x':''):'Aucun jeu pour le moment';
 $('#games').innerHTML=games.map(g=>`<article class="game-card${g.missing?' missing':''}"><button class="game-open" data-play="${escapeText(g.id)}" aria-label="Jouer à ${escapeText(g.title)}"><div class="cover" style="--hue:${hue(g.id)}">${g.cover?`<img src="/${escapeText(g.cover)}" alt="" loading="lazy">`:`<span>${escapeText(initials(g.title))}</span>`}<div class="system-badge">${escapeText(systemName(g.system).toUpperCase())}</div>${g.favorite?'<b class="favorite-star">♥</b>':''}</div><h3>${escapeText(g.title)}</h3><span class="game-meta">${g.missing?'Fichier introuvable':size(g.size)}</span></button><button class="more" data-more="${escapeText(g.id)}" aria-label="Options de ${escapeText(g.title)}">⋯</button></article>`).join('');
 $('#empty').hidden=games.length>0;
 if(!db.games.length){$('#empty h2').textContent='Une bibliothèque à ton image.';$('#empty p').innerHTML='Ajoute tes fichiers de jeux depuis l’iPhone,<br>ou dépose-les dans Fichiers › Astra Duo › À importer.';$('#emptyImport').hidden=false;$('#empty small').hidden=false;}
 else{$('#empty h2').textContent='Aucun jeu dans cette sélection.';$('#empty p').textContent='Essaie un autre filtre ou ajoute un jeu.';$('#emptyImport').hidden=true;$('#empty small').hidden=true;}
 const last=db.games.filter(g=>g.lastPlayed).sort((a,b)=>b.lastPlayed-a.lastPlayed)[0];
 $('#resumeSection').hidden=!last||filter!=='all'||system!=='all'||!!query;
 if(last)$('#resume').innerHTML=`<div class="resume-card"><span class="resume-icon">▷</span><div><strong>${escapeText(last.title)}</strong><small>${escapeText(systemName(last.system))} · Reprise automatique</small></div><button class="primary" data-play="${escapeText(last.id)}">Reprendre ↗</button></div>`;
 $('#storage').textContent=db.freeBytes?size(db.freeBytes)+' disponibles sur cet iPhone':'Tes consoles · Une seule bibliothèque';
 $$('#nav button,[data-filter]').forEach(b=>b.classList.toggle('active',b.dataset.filter===filter));
 $('#systemSelect').value=system;
 $$('#import,#emptyImport').forEach(b=>{b.disabled=db.busy;b.style.opacity=db.busy?'.5':'1';});
}
function openGame(id){
 chosen=db.games.find(g=>g.id===id);if(!chosen)return;
 $('#gameName').textContent=chosen.title;$('#gameSystem').textContent=systemName(chosen.system);
 $('#playChoice').textContent='▶ Reprendre / Jouer';
 $('#gcCompatChoice').hidden=chosen.system!=='gc';
 $('#threeDSModeChoice').hidden=chosen.system!=='3ds';
 $('#threeDSModeChoice').textContent='Mode 3DS : '+(chosen.threeDSMode==='original'?'3DS d’origine · essai':chosen.threeDSMode==='original_cpu'?'3DS d’origine · shaders CPU':'standard');
 $('#favoriteChoice').textContent=chosen.favorite?'♥ Retirer des favoris':'♡ Ajouter aux favoris';
 $('#gameDialog').showModal();
}
document.addEventListener('click',e=>{
 const play=e.target.closest('[data-play]');if(play){post('play',{id:play.dataset.play,resume:true});return;}
 const more=e.target.closest('[data-more]');if(more){openGame(more.dataset.more);return;}
 const f=e.target.closest('[data-filter]');if(f){filter=f.dataset.filter;system='all';if($('#navigationDialog').open)$('#navigationDialog').close();render();return;}
 const close=e.target.closest('[data-close]');if(close)$('#'+close.dataset.close).close();
});
// Appui long sur une jaquette : options du jeu, comme le bouton ⋯.
let pressTimer=null,pressed=false;
document.addEventListener('touchstart',e=>{const card=e.target.closest('.game-open');if(!card)return;pressed=false;pressTimer=setTimeout(()=>{pressed=true;openGame(card.dataset.play);},550);},{passive:true});
['touchend','touchmove','touchcancel'].forEach(t=>document.addEventListener(t,()=>clearTimeout(pressTimer),{passive:true}));
document.addEventListener('click',e=>{if(pressed&&e.target.closest('.game-open')){e.stopPropagation();e.preventDefault();pressed=false;}},true);
$('#search').addEventListener('input',render);
$('#import').onclick=$('#emptyImport').onclick=()=>post('import',{system:system!=='all'?system:filter});
$('#systemSelect').onchange=e=>{system=e.target.value;filter='all';render();};
$('#settings').onclick=()=>$('#settingsDialog').showModal();
$('#covers').onclick=()=>post('covers');
$('#importReport').onclick=()=>post('importReport');
$('#gcReport').onclick=()=>post('sessionReport');
$('#jitHelp').onclick=()=>post('jitHelp');
$('#bios').onclick=()=>post('bios');$('#export').onclick=()=>post('export');$('#about').onclick=()=>post('about');
$('#playChoice').onclick=()=>{$('#gameDialog').close();post('play',{id:chosen.id,resume:true});};
$('#startChoice').onclick=()=>{$('#gameDialog').close();post('play',{id:chosen.id,resume:false});};
$('#gcCompatChoice').onclick=()=>{$('#gameDialog').close();post('play',{id:chosen.id,resume:false,gcCompatibility:true});};
$('#threeDSModeChoice').onclick=()=>{$('#gameDialog').close();post('threeDSMode',{id:chosen.id});};
$('#favoriteChoice').onclick=()=>{$('#gameDialog').close();post('favorite',{id:chosen.id});};
$('#coverChoice').onclick=()=>{$('#gameDialog').close();post('cover',{id:chosen.id});};
$('#removeChoice').onclick=()=>{$('#gameDialog').close();post('remove',{id:chosen.id});};
$('#renameChoice').onclick=()=>{$('#gameDialog').close();$('#renameInput').value=chosen.title;$('#renameDialog').showModal();};
$('#renameSave').onclick=()=>{post('rename',{id:chosen.id,title:$('#renameInput').value});$('#renameDialog').close();};
$('#mobileMenu').onclick=()=>$('#navigationDialog').showModal();
$('#mobileSettings').onclick=()=>{$('#navigationDialog').close();$('#settingsDialog').showModal();};
// Toucher en dehors d'une fenêtre la ferme.
$$('dialog').forEach(d=>d.addEventListener('click',event=>{if(event.target!==d)return;const r=d.getBoundingClientRect();if(event.clientX<r.left||event.clientX>r.right||event.clientY<r.top||event.clientY>r.bottom)d.close();}));
render();
