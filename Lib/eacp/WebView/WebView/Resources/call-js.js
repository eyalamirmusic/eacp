// Called with the script's source. Evaluates it in this function's scope and
// returns 'OK' + the result (a string as is, undefined as '', anything else as
// JSON) or 'ER' + the error message.
(function (__eacpScript) {
  try {
    var __r = eval(__eacpScript);
    return 'OK' + (typeof __r === 'string' ? __r
                   : __r === undefined ? '' : JSON.stringify(__r));
  } catch (e) {
    return 'ER' + String(e && e.message ? e.message : e);
  }
})
