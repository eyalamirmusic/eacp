const startBtn = document.getElementById('start');
const stopBtn  = document.getElementById('stop');
const video    = document.getElementById('preview');
const status   = document.getElementById('status');
const levelBar = document.querySelector('#level > div');

let stream = null;
let audioCtx = null;
let analyser = null;
let rafId = null;

function setStatus(msg) { status.textContent = msg; }

function updateLevel()
{
    const buf = new Uint8Array(analyser.fftSize);
    analyser.getByteTimeDomainData(buf);
    let peak = 0;
    for (const v of buf) peak = Math.max(peak, Math.abs(v - 128));
    levelBar.style.width = Math.min(100, (peak / 128) * 200) + '%';
    rafId = requestAnimationFrame(updateLevel);
}

async function start()
{
    startBtn.disabled = true;
    setStatus('Requesting camera and microphone...');
    try
    {
        stream = await navigator.mediaDevices.getUserMedia({
            video: true,
            audio: true,
        });
        video.srcObject = stream;

        audioCtx = new (window.AudioContext || window.webkitAudioContext)();
        const src = audioCtx.createMediaStreamSource(stream);
        analyser = audioCtx.createAnalyser();
        analyser.fftSize = 1024;
        src.connect(analyser);
        updateLevel();

        stopBtn.disabled = false;
        setStatus('Streaming.');
    }
    catch (err)
    {
        startBtn.disabled = false;
        setStatus('Error: ' + err.name + ' — ' + err.message);
    }
}

function stop()
{
    if (rafId) cancelAnimationFrame(rafId);
    rafId = null;
    if (stream) stream.getTracks().forEach(t => t.stop());
    stream = null;
    if (audioCtx) audioCtx.close();
    audioCtx = null;
    video.srcObject = null;
    levelBar.style.width = '0%';
    startBtn.disabled = false;
    stopBtn.disabled = true;
    setStatus('Stopped.');
}

startBtn.addEventListener('click', start);
stopBtn.addEventListener('click', stop);
