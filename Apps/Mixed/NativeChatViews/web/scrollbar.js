// A macOS-like overlay scrollbar drawn over the right edge of `list`, for the
// js scroll mode, where the list's own scrollbar is gone. Every scroll it makes
// goes through scrollTo(y), so the caller reports in the same tick. update()
// re-reads the list's geometry and scroll position; call it after each change.
function createScrollbar(list, scrollTo, pageStep) {
  const inset = 3;
  const minimumThumb = 30;
  const trackWidth = 11;

  const track = document.createElement('div');
  track.className = 'scroll-track';
  track.style.width = trackWidth + 'px';
  const thumb = document.createElement('div');
  thumb.className = 'scroll-thumb';
  track.appendChild(thumb);
  document.body.appendChild(track);

  let thumbTop = 0;
  let thumbHeight = 0;
  let drag = null;

  function trackHeight() {
    return Math.max(list.clientHeight - inset * 2, 0);
  }

  function maxTop() {
    return Math.max(list.scrollHeight - list.clientHeight, 0);
  }

  function travel() {
    return Math.max(trackHeight() - thumbHeight, 1);
  }

  function update() {
    const rect = list.getBoundingClientRect();
    track.style.top = (rect.top + inset) + 'px';
    track.style.height = trackHeight() + 'px';
    track.style.left = (rect.right - trackWidth - inset) + 'px';

    const scrollable = maxTop() > 0;
    track.style.display = scrollable ? '' : 'none';

    if (!scrollable)
      return;

    thumbHeight = Math.max(trackHeight() * list.clientHeight / list.scrollHeight,
                           minimumThumb);
    thumbTop = travel() * list.scrollTop / maxTop();
    thumb.style.height = thumbHeight + 'px';
    thumb.style.transform = 'translateY(' + thumbTop + 'px)';
  }

  thumb.addEventListener('pointerdown', (event) => {
    event.preventDefault();
    event.stopPropagation();
    thumb.setPointerCapture(event.pointerId);
    drag = {startY: event.clientY, startTop: list.scrollTop};
    track.classList.add('dragging');
  });

  thumb.addEventListener('pointermove', (event) => {
    if (!drag)
      return;
    const moved = event.clientY - drag.startY;
    scrollTo(drag.startTop + moved * maxTop() / travel());
  });

  function endDrag(event) {
    if (!drag)
      return;
    drag = null;
    track.classList.remove('dragging');
    if (thumb.hasPointerCapture(event.pointerId))
      thumb.releasePointerCapture(event.pointerId);
  }

  thumb.addEventListener('pointerup', endDrag);
  thumb.addEventListener('pointercancel', endDrag);

  track.addEventListener('pointerdown', (event) => {
    if (event.target !== track)
      return;
    event.preventDefault();
    const y = event.clientY - track.getBoundingClientRect().top;
    const direction = y < thumbTop ? -1 : 1;
    scrollTo(list.scrollTop + direction * pageStep());
  });

  track.addEventListener('wheel', (event) => {
    list.dispatchEvent(new WheelEvent('wheel', event));
    event.preventDefault();
  }, {passive: false});

  return {update};
}
