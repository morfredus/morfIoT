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

function say(text) { $('#message').textContent = text || ''; }

// Execute une action et affiche son erreur au lieu de l'avaler.
async function run(action, done) {
  say('…');
  try { await action(); say(done || ''); } catch (e) { say(e.message); }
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
  box.append(el('h3', {}, d.name),
    el('p', { className: 'info' }, `${d.ref} · ${d.integration}`,
      el('span', { className: 'badge ' + (d.reachable ? 'ok' : 'err') },
        d.reachable ? 'joignable' : 'injoignable')));
  if (d.error) box.append(el('p', { className: 'error' }, d.error));
  if (has('switch')) {
    box.append(el('p', {}, el('button', {
      className: s.on ? 'on' : '', onclick: () => control(d, 'switch', !s.on),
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
  if (s.temperature !== undefined)
    box.append(el('p', {}, `Température : ${s.temperature} °C` +
      (s.humidity !== undefined ? ` · humidité ${s.humidity} %` : '')));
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
  const root = $('#devices');
  // Ne pas reconstruire la page pendant une saisie.
  if (root.contains(document.activeElement) && document.activeElement.tagName !== 'BUTTON') return;
  if (root.querySelector('details[open]')) return;
  const rooms = new Map();
  for (const d of devices) {
    const room = d.room || 'Sans pièce';
    if (!rooms.has(room)) rooms.set(room, []);
    rooms.get(room).push(d);
  }
  root.replaceChildren(...[...rooms].sort().flatMap(([room, list]) => [
    el('h2', {}, room),
    el('div', { className: 'grid' }, ...list.map(card)),
  ]));
  if (!devices.length)
    root.append(el('p', {}, 'Aucun équipement. Configurer une intégration, puis Découvrir.'));
}

async function renderStatus() {
  const { integrations } = await api('/integrations');
  for (const i of integrations) {
    const node = $(`[data-status="${i.name}"]`);
    if (node)
      node.textContent = i.configured
        ? 'Configuré' + (i.keys ? ` (${i.keys} clés)` : '')
        : 'Pas encore configuré';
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

document.querySelectorAll('nav button').forEach((b) => {
  b.onclick = () => {
    tab = b.dataset.tab;
    document.querySelectorAll('nav button').forEach((x) => x.classList.toggle('on', x === b));
    document.querySelectorAll('main').forEach((m) => { m.hidden = m.id !== tab; });
    say('');
    if (tab === 'integrations') renderStatus().catch((e) => say(e.message));
    else refresh();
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
refresh();
setInterval(() => { if (tab === 'devices' && !document.hidden) refresh(); }, 5000);
