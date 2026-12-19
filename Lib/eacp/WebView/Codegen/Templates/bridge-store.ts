export const {{stateHook}} = makeBridgeStore({
    backend,
    event: '{{event}}',
    fetch: {{fetch}},
    shouldFetch: isBackendAvailable,
    initial: {{initial}},
});
