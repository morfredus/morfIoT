// Direct d'une camera : le navigateur dialogue lui-meme avec le serveur de
// signalisation X-Sense (WebRTC). morfIoT ne fournit que le ticket, de courte duree.
'use strict';
const ref = decodeURIComponent(location.hash.slice(1));
const video = document.getElementById('video');
const logBox = document.getElementById('log');
// Dans une carte (?embed), le titre et le bouton d'arret sont ceux de la carte.
const embedded = location.search === '?embed';
document.body.classList.toggle('embed', embedded);
// Journal a l'ecran : sert a comprendre un echec. Ne jamais y mettre le ticket.
const stateBox = document.getElementById('state');
const log = (text) => {
  logBox.textContent += `${new Date().toLocaleTimeString()}  ${text}\n`;
  stateBox.textContent = text;   // dans une carte, seule la derniere ligne est visible
};
video.onplaying = () => { stateBox.hidden = true; };
const b64 = (o) => btoa(String.fromCharCode(...new TextEncoder().encode(JSON.stringify(o))));
const unb64 = (s) => JSON.parse(new TextDecoder().decode(Uint8Array.from(atob(s), (c) => c.charCodeAt(0))));
const parse = (s) => { try { return JSON.parse(s); } catch (e) { /* pas du JSON */ }
  try { return unb64(s); } catch (e) { return s; } };

let ws, pc, timer, watchdog, tries = 0;

function stop(why) {
  clearTimeout(timer);
  clearTimeout(watchdog);
  if (ws) { ws.onclose = null; ws.close(); }
  if (pc) pc.close();
  ws = pc = undefined;
  video.srcObject = null;
  if (why) log(why);
}

// Les cameras n'envoient que du H264 et du son PCMU.
function prefer(transceiver, kind, mime) {
  const all = (RTCRtpReceiver.getCapabilities(kind) || {}).codecs || [];
  const wanted = all.filter((c) => c.mimeType.toLowerCase() === mime);
  if (wanted.length && transceiver.setCodecPreferences) transceiver.setCodecPreferences(wanted);
  else if (!wanted.length) log(`Codec absent de ce navigateur : ${mime}`);
}

async function start() {
  stop();
  stateBox.hidden = false;
  log('Demande du ticket...');
  const res = await fetch(`/api/v1/devices/${encodeURIComponent(ref)}/live`, { method: 'POST' });
  const t = await res.json();
  if (!res.ok) return log(`Refus : ${t.error}`);

  const ice = (t.iceServer || []).map((s) => ({ urls: s.urls || s.url,
    username: s.username, credential: s.credential })).filter((s) => s.urls);
  log(`Ticket reçu (${ice.length} serveurs ICE).`);
  pc = new RTCPeerConnection({ iceServers: ice });
  pc.ontrack = (e) => { video.srcObject = e.streams[0] || new MediaStream([e.track]);
    log(`Piste ${e.track.kind} reçue.`); };
  pc.onconnectionstatechange = () => log(`Liaison : ${pc.connectionState}`);
  prefer(pc.addTransceiver('audio', { direction: 'recvonly' }), 'audio', 'audio/pcmu');
  prefer(pc.addTransceiver('video', { direction: 'recvonly' }), 'video', 'video/h264');
  pc.createDataChannel('data-channel-of-');
  await pc.setLocalDescription(await pc.createOffer());
  // Attendre les candidats locaux, trois secondes au plus.
  await new Promise((done) => {
    if (pc.iceGatheringState === 'complete') return done();
    pc.onicegatheringstatechange = () => pc.iceGatheringState === 'complete' && done();
    setTimeout(done, 3000);
  });

  // Candidats a part, sans TCP ni boucle locale, comme l'application X-Sense.
  const mine = [];
  let mid = null, index = -1;
  const sdp = pc.localDescription.sdp.split('\r\n').filter((line) => {
    if (line.startsWith('m=')) { index += 1; mid = null; }
    if (line.startsWith('a=mid:')) mid = line.slice(6);
    if (!line.startsWith('a=candidate:')) return true;
    if (line.split(' ')[2].toLowerCase() !== 'tcp' && !/127\.0\.0\.1| ::1 /.test(line))
      mine.push({ sdpMid: mid, sdpMLineIndex: index, candidate: line.slice(2) });
    return false;
  }).join('\r\n');

  const host = String(t.signalServer).replace(/^[a-z]+:\/\//, '').replace(/\/$/, '');
  const session = `Android-${t.id}-${Date.now()}`;
  const peer = t.serialNumber;
  const early = [];
  let offered = false, answered = false;
  const send = (messageType, payload, extra) => ws.send(JSON.stringify({ messageType,
    messagePayload: b64(payload), recipientClientId: peer, senderClientId: t.id,
    sessionId: session, ...extra }));

  ws = new WebSocket(`wss://${host}/${t.groupId}/${t.role}/${t.id}` +
    `?traceId=${t.traceId}&time=${t.time}&sign=${t.sign}&name=test-123`);
  ws.onopen = () => log('Serveur de signalisation joint, attente de la caméra...');
  ws.onerror = () => log('Erreur de la signalisation.');
  ws.onclose = (e) => log(`Signalisation fermée (${e.code}).`);
  ws.onmessage = async (event) => {
    const data = parse(typeof event.data === 'string' ? event.data : '');
    if (!data || typeof data !== 'object') return;
    const type = data.messageType || data.event || data.type || data.method;
    const payload = data.messagePayload ?? data.payload ?? data.data;
    log(`Reçu : ${type}`);
    // Une camera encore endormie s'annonce puis repart sans repondre : l'offre sera
    // renvoyee a son prochain PEER_IN.
    if (type === 'PEER_OUT' && !answered) {
      offered = false;
    } else if (type === 'PEER_IN' && !offered) {
      const who = parse(payload);
      const ids = typeof who === 'object' && who
        ? ['clientId', 'serialNumber', 'deviceSn', 'sn', 'id', 'name'].map((k) => String(who[k]))
        : [String(who).trim()];
      if (!ids.includes(peer)) return log('Présence d’un autre client, ignorée.');
      offered = true;
      send('SDP_OFFER', { type: 'offer', sdp },
        { mode: 'vicoo', viewerType: 'a4x_sdk', resolution: '1280x720' });
      mine.forEach((c) => send('ICE_CANDIDATE', c));
      log(`Offre envoyée (${mine.length} candidats).`);
    } else if (type === 'SDP_ANSWER' && !answered) {
      if (data.recipientClientId !== t.id || data.senderClientId !== peer) return;
      answered = true;
      clearTimeout(watchdog);
      const answer = unb64(data.messagePayload).sdp
        .replaceAll('a=setup:actpass', 'a=setup:passive').replaceAll('a=sendrecv', 'a=sendonly');
      await pc.setRemoteDescription({ type: 'answer', sdp: answer })
        .catch((e) => log(`Réponse refusée : ${e.message}`));
      for (const c of early.splice(0)) pc.addIceCandidate(c).catch(() => {});
    } else if (type === 'ICE_CANDIDATE') {
      const c = parse(payload);
      if (!c || !c.candidate) return;
      if (pc.remoteDescription) pc.addIceCandidate(c).catch(() => {});
      else early.push(c);
    }
  };
  // Pas de reponse : la camera dort encore, redemander un ticket (trois essais en tout).
  watchdog = setTimeout(() => {
    tries += 1;
    if (tries < 3) {
      log('La caméra ne répond pas encore, nouvel essai...');
      launch();
    } else stop('La caméra ne répond pas. Réessayer dans un instant.');
  }, 20000);
  timer = setTimeout(() => {
    stop('Arrêt automatique après une minute.');
    if (embedded) parent.postMessage('live-end', location.origin);
  }, 60000);
}

const run = () => { tries = 0; logBox.textContent = ''; launch(); };
const launch = () => start().catch((e) => log(`Échec : ${e.message}`));
document.getElementById('stop').onclick = () => stop('Arrêté.');
document.getElementById('again').onclick = run;
document.getElementById('full').onclick = () => video.requestFullscreen();
window.addEventListener('pagehide', () => stop());
run();
