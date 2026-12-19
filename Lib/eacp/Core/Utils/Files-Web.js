addToLibrary({
  eacp_web_script_path__deps: ['$stringToUTF8', '$lengthBytesUTF8'],
  eacp_web_script_path: (buffer, capacity) => {
    let name = typeof _scriptName === 'string' ? _scriptName : '';
    if (name && !ENVIRONMENT_IS_NODE) {
      try {
        name = new URL(name).pathname;
      } catch (e) {}
    }
    if (capacity > 0) stringToUTF8(name, buffer, capacity);
    return lengthBytesUTF8(name);
  },
});
