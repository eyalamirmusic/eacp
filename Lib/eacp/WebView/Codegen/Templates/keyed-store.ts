const {{storeVar}} = makeKeyedStore({
    backend,
    event: '{{event}}',
    fetch: {{fetch}},
    shouldFetch: isBackendAvailable,
    initial: {{initial}},
    getItems: (s) => s.{{collectionField}},
    getKey:   (i) => i.{{keyField}},
});
export const {{stateHook}} = {{storeVar}}.useAll;
export const use{{idsBase}}Ids = {{storeVar}}.useIds;
export const use{{itemType}} = {{storeVar}}.useItem;
