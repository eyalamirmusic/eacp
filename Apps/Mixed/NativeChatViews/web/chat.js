// Builds the conversation, then reports where every .native-slot sits through
// the "layout" message handler as "x y w h;id x y w h;...;@ms": the list's
// visible rect first, then each slot, all in page coordinates, then the wall
// clock time the report was made, for the native side's latency figures.
//
// ?scroll=js (the default) makes the list overflow:hidden, so WebKit has no
// user scrolling of its own to do, and every way of scrolling it - wheel,
// keys, the drawn scrollbar, native's forwarded wheel - goes through
// scrollListTo, which reports in the same tick. ?scroll=native leaves
// scrolling to WebKit and reports from the scroll event, which arrives after
// the content has moved.
const list = document.getElementById('list');
const scrollMode =
  new URLSearchParams(location.search).get('scroll') === 'native' ? 'native' : 'js';
document.getElementById('scroll-mode').textContent = 'scroll: ' + scrollMode;
document.body.classList.toggle('js-scroll', scrollMode === 'js');
let scrollbar = null;

function addMessage(message, index) {
  const previous = conversation[index - 1];
  const row = document.createElement('div');
  row.className = 'row ' + (message.me ? 'me' : 'them');

  if (!previous || previous.me !== message.me) {
    const meta = document.createElement('div');
    meta.className = 'meta';
    meta.textContent = (message.me ? 'You' : 'Maya') + ' · ' + message.time;
    row.appendChild(meta);
  }

  const bubble = document.createElement('div');
  bubble.className = 'bubble';
  bubble.textContent = message.text;

  if (/\bNative\b/.test(message.text)) {
    bubble.classList.add('has-native');
    const slot = document.createElement('div');
    slot.className = 'native-slot';
    slot.textContent = 'native view placeholder';
    bubble.appendChild(slot);
  }

  row.appendChild(bubble);
  list.appendChild(row);
}

conversation.forEach(addMessage);

function post(name, body) {
  const handlers = window.webkit && window.webkit.messageHandlers;
  if (handlers && handlers[name])
    handlers[name].postMessage(body);
}

function rectText(r) {
  return [r.left, r.top, r.width, r.height].map(n => n.toFixed(1)).join(' ');
}

let reportedScrollTop = null;

function reportLayout() {
  reportedScrollTop = list.scrollTop;
  const parts = [rectText(list.getBoundingClientRect())];
  document.querySelectorAll('.native-slot').forEach((slot, index) => {
    parts.push(index + ' ' + rectText(slot.getBoundingClientRect()));
  });
  parts.push('@' + (performance.timeOrigin + performance.now()).toFixed(3));
  post('layout', parts.join(';'));

  if (scrollbar)
    scrollbar.update();
}

function maxScrollTop() {
  return Math.max(list.scrollHeight - list.clientHeight, 0);
}

function scrollListTo(y) {
  const top = Math.min(Math.max(y, 0), maxScrollTop());

  if (top === list.scrollTop)
    return;

  list.scrollTop = top;
  reportLayout();
}

function scrollListBy(dx, dy) {
  scrollListTo(list.scrollTop + dy);
}

function pageStep() {
  return Math.max(list.clientHeight - 40, 40);
}

function isTextEntry(element) {
  return element instanceof HTMLInputElement
         || element instanceof HTMLTextAreaElement
         || (element instanceof HTMLElement && element.isContentEditable);
}

function keyScrollTarget(event) {
  switch (event.key) {
    case 'ArrowDown': return list.scrollTop + 40;
    case 'ArrowUp': return list.scrollTop - 40;
    case 'PageDown': return list.scrollTop + pageStep();
    case 'PageUp': return list.scrollTop - pageStep();
    case ' ': return list.scrollTop + (event.shiftKey ? -pageStep() : pageStep());
    case 'Home': return 0;
    case 'End': return maxScrollTop();
    default: return null;
  }
}

function scrollFromKey(event) {
  if (event.metaKey || event.ctrlKey || event.altKey || isTextEntry(event.target))
    return;

  const target = keyScrollTarget(event);

  if (target === null)
    return;

  event.preventDefault();
  scrollListTo(target);
}

function wheelToPixels(event) {
  if (event.deltaMode === WheelEvent.DOM_DELTA_LINE)
    return 40;
  if (event.deltaMode === WheelEvent.DOM_DELTA_PAGE)
    return list.clientHeight;
  return 1;
}

function scrollFromWheel(event) {
  if (event.ctrlKey)
    return;

  event.preventDefault();
  const unit = wheelToPixels(event);
  scrollListBy(event.deltaX * unit, event.deltaY * unit);
}

function reportScroll() {
  if (list.scrollTop !== reportedScrollTop)
    reportLayout();
}

let layoutQueued = false;

function queueLayout() {
  if (layoutQueued)
    return;
  layoutQueued = true;
  requestAnimationFrame(() => { layoutQueued = false; reportLayout(); });
}

if (scrollMode === 'js') {
  list.addEventListener('wheel', scrollFromWheel, {passive: false});
  document.addEventListener('keydown', scrollFromKey);
  scrollbar = createScrollbar(list, scrollListTo, pageStep);
}

list.addEventListener('scroll', reportScroll, {passive: true});
window.addEventListener('resize', queueLayout);
new ResizeObserver(queueLayout).observe(list);
new MutationObserver(queueLayout).observe(list, {childList: true, subtree: true});

window.chatScrollBy = scrollListBy;

// A steady scroll down and back for the timing figures. In js mode each step
// goes through scrollListBy and reports at once; in native mode it sets
// scrollTop and leaves the report to the scroll event. Neither path is a
// wheel gesture, so WebKit's scrolling thread is not involved in either. It
// steps on a timer rather than requestAnimationFrame, which WebKit pauses
// while the window is occluded or the display asleep.
window.chatSyntheticScroll = (seconds) => {
  const start = performance.now();
  const timer = setInterval(() => {
    const elapsed = (performance.now() - start) / 1000;
    if (elapsed >= seconds) {
      clearInterval(timer);
      return;
    }
    const direction = elapsed < seconds / 2 ? 1 : -1;
    if (scrollMode === 'js')
      scrollListBy(0, 9 * direction);
    else
      list.scrollTop += 9 * direction;
  }, 16);
};

window.chatScrollToClipFirstSlot = () => {
  const slot = document.querySelector('.native-slot');
  const top = slot.getBoundingClientRect().top - list.getBoundingClientRect().top;
  if (scrollMode === 'js')
    scrollListTo(list.scrollTop + top + 90);
  else
    list.scrollTop += top + 90;
};

reportLayout();
