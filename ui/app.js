/*
 * morfIoT - page d'administration
 * Copyright (C) 2026 morfredus
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Simple consommateur de l'API morfiot/1. Aucune logique metier ici.
 * Les noms venant des appareils sont poses avec textContent, jamais en HTML.
 */
'use strict';

const $ = (sel, root = document) => root.querySelector(sel);
let tab = 'devices';
let live = '';   // ref de la camera dont le direct joue dans sa carte
let room = localStorage.getItem('room') || '';

async function api(path, method = 'GET', body) {
  const res = await fetch('/api/v1' + path, {
    method,
    headers: body ? { 'Content-Type': 'application/json' } : {},
    body: body ? JSON.stringify(body) : undefined,
  });
  const data = await res.json().catch(() => ({}));
  if (!res.ok) throw new Error(data.error || res.statusText);
  return data;
}

function say(text, failed = false) {
  const node = $('#message');
  node.textContent = text || '';
  node.classList.toggle('err', failed);
}

let pressed = null;
document.addEventListener('click', (e) => { pressed = e.target.closest('button'); }, true);

// Execute une action et affiche son erreur au lieu de l'avaler. Le bouton presse
// clignote tant que l'appareil n'a pas repondu.
async function run(action, done) {
  const button = pressed;
  pressed = null;
  button?.classList.add('busy');
  say('…');
  try {
    await action();
    say(done || '');
  } catch (e) {
    say(e.message, true);
  }
  button?.classList.remove('busy');
}

function el(tag, props = {}, ...children) {
  const node = Object.assign(document.createElement(tag), props);
  node.append(...children.filter((c) => c !== null && c !== undefined));
  return node;
}

function control(d, capability, value) {
  return run(() => api(`/devices/${d.ref}/commands`, 'POST', { capability, value }))
    .then(refresh);
}

function slider(label, min, max, value, onChange) {
  const input = el('input', { type: 'range', min, max, value: value ?? min });
  input.onchange = () => onChange(Number(input.value));
  return el('label', {}, label, input);
}

// Couleur : l'API parle teinte/saturation, le selecteur du navigateur en RVB.
function hsToHex(h, s) {
  const f = (n) => {
    const k = (n + h / 60) % 6;
    const v = 1 - (s / 100) * Math.max(0, Math.min(k, 4 - k, 1));
    return Math.round(v * 255).toString(16).padStart(2, '0');
  };
  return '#' + f(5) + f(3) + f(1);
}

function hexToHs(hex) {
  const [r, g, b] = [1, 3, 5].map((i) => parseInt(hex.substr(i, 2), 16) / 255);
  const max = Math.max(r, g, b), d = max - Math.min(r, g, b);
  let h = 0;
  if (d) {
    if (max === r) h = ((g - b) / d + 6) % 6;
    else if (max === g) h = (b - r) / d + 2;
    else h = (r - g) / d + 4;
  }
  return { h: Math.round(h * 60), s: max ? Math.round((d / max) * 100) : 0 };
}

function card(d) {
  const s = d.state || {}, has = (c) => d.capabilities.includes(c);
  const box = el('section', { className: 'card device' });
  box.dataset.ref = d.ref;
  box.append(el('h3', {}, d.name),
    el('p', { className: 'info' }, `${d.ref} · ${d.integration}`,
      el('span', { className: 'badge ' + (d.reachable ? 'ok' : 'err') },
        d.reachable ? 'joignable' : 'injoignable')));
  if (d.error) box.append(el('p', { className: 'error' }, d.error));
  if (has('switch')) {
    box.append(el('p', {}, el('button', {
      className: s.on ? 'switch on' : 'switch', ariaPressed: String(!!s.on), onclick: () => control(d, 'switch', !s.on),
    }, s.on ? 'Allumé' : 'Éteint')));
  }
  if (has('brightness'))
    box.append(slider('Luminosité', 1, 100, s.brightness, (v) => control(d, 'brightness', v)));
  if (has('color_temperature'))
    box.append(slider('Blanc (K)', 2000, 6500, s.color_temperature,
      (v) => control(d, 'color_temperature', v)));
  if (has('color')) {
    const c = s.color || { h: 0, s: 0 };
    const input = el('input', { type: 'color', value: hsToHex(c.h, c.s) });
    input.onchange = () => control(d, 'color', hexToHs(input.value));
    box.append(el('label', {}, 'Couleur', input));
  }
  if (has('scene')) {
    const list = el('select', {}, el('option', { value: '' }, 'Choisir...'),
      ...(s.scenes || []).map((scene) => el('option', { value: scene.id }, scene.name)));
    // Rendre le focus : une liste qui le garde bloquerait la relecture de la page.
    list.onchange = () => { const id = list.value; list.value = ''; list.blur(); control(d, 'scene', id); };
    box.append(el('label', {}, 'Scène', list));
  }
  if (s.temperature !== undefined)
    box.append(el('p', {}, `Température : ${s.temperature} °C` +
      (s.humidity !== undefined ? ` · humidité ${s.humidity} %` : '')));
  if (s.alarm !== undefined)
    box.append(el('p', {}, el('span', { className: 'badge ' + (s.alarm ? 'err' : 'ok') },
      s.alarm ? 'ALARME' : 'pas d’alarme')));
  // Au choix quand elles different : la derniere image ou celle du dernier evenement.
  const two = s.image && s.event_image && s.event_image_time !== s.image_time;
  const onEvent = two && localStorage.getItem(`image:${d.id}`) === 'event';
  const src = onEvent ? s.event_image : s.image;
  const time = onEvent ? s.event_image_time : s.image_time;
  if (two) {
    const pick = el('select', {}, el('option', { value: 'last' }, 'Dernière image'),
      el('option', { value: 'event' }, 'Dernier événement'));
    pick.value = onEvent ? 'event' : 'last';
    pick.onchange = () => { localStorage.setItem(`image:${d.id}`, pick.value); pick.blur(); refresh(); };
    box.append(el('label', {}, 'Image', pick));
  }
  const playing = live === d.ref;
  if (playing) {
    // Meme page que le direct en grand, a la taille de la carte.
    const frame = el('iframe', { className: 'live', src: `live.html?embed#${encodeURIComponent(d.ref)}`,
      title: `Direct de ${d.name}` });
    frame.allow = 'autoplay; fullscreen';
    box.append(frame);
  } else if (src) {
    const img = el('img', { className: 'snapshot', src, referrerPolicy: 'no-referrer',
      alt: `Dernière image de ${d.name}` });
    img.onerror = () => img.replaceWith(el('p', { className: 'info' }, 'Image indisponible'));
    box.append(el('a', { href: src, target: '_blank', rel: 'noopener noreferrer' }, img));
    if (time)
      box.append(el('p', { className: 'info' },
        `Image du ${new Date(time * 1000).toLocaleString()}`));
  }
  if (has('camera')) {
    const again = el('button', {}, 'Actualiser l’image');
    again.onclick = () => control(d, 'refresh', true);
    const toggle = el('button', {}, playing ? 'Revenir à l’image' : 'Direct');
    toggle.onclick = () => showLive(playing ? '' : d.ref);
    box.append(again, ' ', toggle);
    if (playing) {
      const full = el('button', {}, 'En grand');
      full.onclick = () => box.querySelector('iframe').requestFullscreen();
      box.append(' ', full);
    }
  }
  if (s.motion_count !== undefined)
    box.append(el('p', {}, s.motion_time
      ? `Dernier mouvement : ${new Date(s.motion_time * 1000).toLocaleString()}` +
        (s.motion ? ` (${s.motion})` : '') + ` · ${s.motion_count} sur 24 h`
      : 'Aucun mouvement sur 24 h'));
  if (s.battery_percent !== undefined)
    box.append(el('p', { className: 'info' }, `Pile : ${s.battery_percent} %`));
  if (s.co_ppm !== undefined) box.append(el('p', {}, `CO : ${s.co_ppm} ppm`));
  if (s.battery_level !== undefined)
    box.append(el('p', { className: 'info' }, `Pile : ${s.battery_level}/3`));
  if (s.battery_low !== undefined)
    box.append(el('p', { className: s.battery_low ? 'error' : 'info' },
      s.battery_low ? 'Pile faible' : 'Pile correcte'));
  if (s.fault) box.append(el('p', { className: 'error' }, 'Capteur en défaut'));
  if (s.muted) box.append(el('p', { className: 'info' }, 'Sirène en sourdine'));
  if (s.end_of_life) box.append(el('p', { className: 'error' }, 'Capteur en fin de vie'));
  if (has('thermostat')) {
    const input = el('input', { type: 'number', min: 5, max: 25, step: 0.5, value: s.target ?? 19 });
    box.append(el('label', {}, 'Consigne (°C)', input),
      el('p', {},
        el('button', { onclick: () => control(d, 'thermostat', Number(input.value)) }, 'Appliquer'),
        el('button', { onclick: () => control(d, 'thermostat', null) }, 'Programme')));
  }

  const form = el('form', {},
    el('input', { name: 'name', value: d.name, ariaLabel: 'Nom' }),
    el('input', { name: 'room', value: d.room, placeholder: 'Pièce', ariaLabel: 'Pièce' }),
    el('input', { name: 'ref', value: d.ref, ariaLabel: 'Référence' }),
    el('button', {}, 'Enregistrer'),
    el('button', {
      type: 'button',
      onclick: () => confirm(`Retirer « ${d.name} » ?`)
        && run(() => api(`/devices/${d.ref}`, 'DELETE')).then(refresh),
    }, 'Retirer'));
  form.onsubmit = (e) => {
    e.preventDefault();
    run(() => api(`/devices/${d.ref}`, 'PATCH', Object.fromEntries(new FormData(form))), 'Enregistré')
      .then(refresh);
  };
  box.append(el('details', {}, el('summary', {}, 'Modifier'), form));
  return box;
}

async function renderDevices() {
  const { devices } = await api('/devices');
  const root = $('#list');
  if (root.querySelector('.busy')) return;
  // Ne pas reconstruire la page pendant une saisie.
  if (root.contains(document.activeElement)
      && !['BUTTON', 'IFRAME'].includes(document.activeElement.tagName)) return;
  if (root.querySelector('details[open]')) return;
  const rooms = new Map();
  for (const d of devices) {
    const name = d.room || 'Sans pièce';
    if (!rooms.has(name)) rooms.set(name, []);
    rooms.get(name).push(d);
  }
  const names = [...rooms.keys()].sort();
  if (!rooms.has(room)) room = names[0] || '';
  // Une alarme doit se voir meme depuis l'onglet d'une autre piece.
  $('#rooms').replaceChildren(...names.map((name) => {
    const alarm = rooms.get(name).some((d) => d.state?.alarm);
    return el('button', {
      className: [name === room && 'on', alarm && 'alarm'].filter(Boolean).join(' '),
      onclick: () => { room = name; localStorage.setItem('room', room); document.activeElement.blur(); live = ''; root.replaceChildren(); refresh(); },
    }, (alarm ? '⚠ ' : '') + name);
  }));
  // Pendant un direct, ne pas deplacer sa carte (la video repartirait de zero) : ne
  // rafraichir que les autres.
  if (live && root.querySelector('iframe.live')) {
    const nodes = [...root.querySelectorAll('.device')];
    for (const d of rooms.get(room) || []) {
      const node = nodes.find((n) => n.dataset.ref === d.ref);
      if (node && d.ref !== live) node.replaceWith(card(d));
    }
    return;
  }
  root.replaceChildren(el('div', { className: 'grid' }, ...(rooms.get(room) || []).map(card)));
  if (!devices.length)
    root.replaceChildren(el('p', {}, 'Aucun équipement. Configurer une intégration, puis Découvrir.'));
}

// Un seul direct a la fois : il reveille la camera et tire sur sa batterie.
function showLive(ref) {
  live = ref;
  $('#list').replaceChildren();
  refresh();
}
window.addEventListener('message', (e) => {
  if (e.origin === location.origin && e.data === 'live-end') showLive('');
});

async function renderStatus() {
  const { integrations } = await api('/integrations');
  for (const i of integrations) {
    const node = $(`[data-status="${i.name}"]`);
    if (node)
      node.textContent = i.configured
        ? 'Configuré' + (i.keys ? ` (${i.keys} clés)` : '')
        : 'Pas encore configuré';
    if (node && i.relink) node.textContent += ' · pour les caméras, relier de nouveau le compte';
    if (i.mqtt) {
      const m = i.mqtt;
      $('#mqtt').textContent = m.error || [
        `Adresse : ${m.addresses.join(' ou ')}`, `Port : ${m.port}`,
        `Utilisateur : ${m.user}`, `Mot de passe : ${m.password}`,
        m.connected ? 'Base connectée' : 'Base non connectée',
        ...m.devices.map((d) => `${d.model || d.id} : ${d.entities.join(', ')}`)].join('\n');
    }
  }
}

async function renderEvents() {
  const { events } = await api('/events');
  $('#event-list').replaceChildren(...events.reverse().map((e) => el('li', {},
    `${new Date(e.ts * 1000).toLocaleString()} · ${e.kind} · ${e.ref}` +
    (e.detail ? ` · ${e.detail}` : ''))));
}

function refresh() {
  const render = { devices: renderDevices, events: renderEvents }[tab];
  return render ? render().catch((e) => say(e.message)) : undefined;
}

async function discover(name) {
  const { devices } = await api(`/integrations/${name}/discover`, 'POST', {});
  const root = $(`[data-found="${name}"]`);
  root.replaceChildren(...devices.map((f) => {
    const label = el('input', { value: f.name, ariaLabel: 'Nom' });
    const room = el('input', { placeholder: 'Pièce', ariaLabel: 'Pièce' });
    const add = el('button', { disabled: f.registered }, f.registered ? 'Déjà ajouté' : 'Ajouter');
    add.onclick = () => run(async () => {
      await api('/devices', 'POST', {
        integration: name, native_id: f.native_id, type: f.type,
        capabilities: f.capabilities, params: f.params,
        name: label.value, room: room.value,
      });
      add.disabled = true;
    }, 'Ajouté');
    return el('p', {}, label, room, add);
  }));
  if (!devices.length) root.textContent = 'Rien trouvé.';
}

const setup = (name, body) => api(`/integrations/${name}/setup`, 'POST', body);

document.querySelectorAll('nav button[data-tab]').forEach((b) => {
  b.onclick = () => {
    tab = b.dataset.tab;
    localStorage.setItem('tab', tab);
    if (live) { live = ''; $('#list').replaceChildren(); }
    document.querySelectorAll('nav button[data-tab]').forEach((x) => x.classList.toggle('on', x === b));
    document.querySelectorAll('main').forEach((m) => { m.hidden = m.id !== tab; });
    say('');
    if (tab === 'integrations') renderStatus().catch((e) => say(e.message));
    else refresh();
  };
});

document.querySelectorAll('[data-sys]').forEach((b) => {
  b.onclick = () => {
    localStorage.setItem('system', b.dataset.sys);
    document.querySelectorAll('[data-sys]').forEach((x) => x.classList.toggle('on', x === b));
    document.querySelectorAll('[data-system]').forEach((s) => {
      s.hidden = s.dataset.system !== b.dataset.sys;
    });
    say('');
    renderStatus().catch((e) => say(e.message));
  };
});

document.querySelectorAll('[data-discover]').forEach((b) => {
  b.onclick = () => run(() => discover(b.dataset.discover));
});

$('#tuya-import').onclick = () => run(async () => {
  const text = $('#tuya-keys').value.trim();
  const body = text.startsWith('[') ? { devices: JSON.parse(text) } : { ini: text };
  await setup('tuya', body);
  $('#tuya-keys').value = '';
  await renderStatus();
}, 'Clés importées');

$('#hue-pair').onclick = () => run(async () => {
  await setup('hue', { host: $('#hue-host').value });
  await renderStatus();
}, 'Pont appairé');

$('#tado-link').onclick = () => run(async () => {
  const { url, code } = await setup('tado', {});
  const link = el('a', { href: url, target: '_blank', rel: 'noopener' }, `Autoriser (code ${code})`);
  $('#tado-url').replaceChildren(link);
});

$('#tado-confirm').onclick = () => run(async () => {
  await setup('tado', { action: 'poll' });
  await renderStatus();
}, 'Compte relié');

$('#xsense').onsubmit = (e) => {
  e.preventDefault();
  run(async () => {
    await setup('xsense', Object.fromEntries(new FormData(e.target)));
    e.target.reset();
    await renderStatus();
  }, 'Compte relié');
};

$('#manual').onsubmit = (e) => {
  e.preventDefault();
  const f = Object.fromEntries(new FormData(e.target));
  run(async () => {
    await api('/devices', 'POST', {
      integration: 'tuya', native_id: f.native_id, name: f.name, room: f.room, type: 'light',
      params: { ip: f.ip, local_key: f.local_key, version: '3.5' },
    });
    e.target.reset();
  }, 'Ajouté');
};

fetch('/status').then((r) => r.json()).then((s) => { $('#version').textContent = 'v' + s.version; });
// Apres un rechargement, revenir ou l'on etait : onglet, piece et systeme.
[['sys', 'system'], ['tab', 'tab']].forEach(([attribute, key]) => {
  const saved = localStorage.getItem(key);
  const button = [...document.querySelectorAll(`[data-${attribute}]`)]
    .find((b) => b.dataset[attribute] === saved);
  if (button) button.click();
});
refresh();
setInterval(() => {
  if (document.hidden) return;
  if (tab === 'devices') refresh();
  if (tab === 'integrations') renderStatus().catch((e) => say(e.message));
}, 5000);
