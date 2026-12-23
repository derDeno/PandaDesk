"use strict";

globalThis.createPandaCoreI18n = function (select, loadCatalog) {
    const preference = "pandacore.language";
    const languages = new Set(Array.from(select.options, option => option.value));
    const catalogs = new Map();
    const messages = new WeakMap();
    const attributes = new WeakMap();
    let active = "en";

    function preferredLanguage() {
        try {
            const saved = localStorage.getItem(preference);
            if (languages.has(saved)) return saved;
        } catch { /* Storage may be disabled in captive browsers. */ }
        return (navigator.languages || [navigator.language])
            .map(locale => locale.toLowerCase().split("-")[0])
            .find(locale => languages.has(locale)) || "en";
    }

    async function catalog(code) {
        if (catalogs.has(code)) return catalogs.get(code);
        try {
            const strings = await loadCatalog(code);
            if (strings && typeof strings === "object" && !Array.isArray(strings)) {
                catalogs.set(code, strings);
                return strings;
            }
        } catch { /* A missing catalog leaves English available. */ }
        return null;
    }

    function translate(key, values = {}, fallback = key) {
        const translated = catalogs.get(active)?.[key] ?? catalogs.get("en")?.[key];
        const text = typeof translated === "string" ? translated : fallback;
        const substitutions = typeof values === "function" ? values(translate) : values;
        return typeof text === "string" ? text.replace(/\{(\w+)\}/g, (token, name) => substitutions[name] ?? token) : text;
    }

    function renderMessage(element) {
        if (!messages.has(element)) {
            const fallback = element.textContent.trim();
            const key = element.getAttribute("data-i18n") || fallback;
            element.setAttribute("data-i18n", key);
            messages.set(element, {key, fallback});
        }
        const {key, values, fallback} = messages.get(element);
        element.textContent = translate(key, values, fallback);
    }

    function setMessage(element, key, values, fallback = key) {
        element.setAttribute("data-i18n", key);
        messages.set(element, {key, values, fallback});
        renderMessage(element);
    }

    function setAttribute(element, attribute, key, values, fallback = key) {
        const bindings = attributes.get(element) || new Map();
        element.setAttribute(`data-i18n-${attribute}`, "");
        bindings.set(attribute, {key, values, fallback});
        attributes.set(element, bindings);
        element.setAttribute(attribute, translate(key, values, fallback));
    }

    function apply() {
        document.querySelectorAll("[data-i18n]").forEach(renderMessage);
        for (const attribute of ["aria-label", "title", "data-tooltip"]) {
            document.querySelectorAll(`[data-i18n-${attribute}]`).forEach(element => {
                const binding = attributes.get(element)?.get(attribute);
                const key = binding?.key ?? (element.getAttribute(`data-i18n-${attribute}`) || element.getAttribute(attribute));
                setAttribute(element, attribute, key, binding?.values, binding?.fallback);
            });
        }
    }

    async function chooseLanguage(code) {
        const english = catalog("en");
        const selected = code === "en" ? english : catalog(code);
        const [, strings] = await Promise.all([english, selected]);
        active = document.documentElement.lang = select.value = strings ? code : "en";
        apply();
        return Boolean(strings);
    }

    const ready = chooseLanguage(preferredLanguage()).finally(() => { select.disabled = false; });
    select.addEventListener("change", async () => {
        const code = select.value;
        if (!languages.has(code)) return;
        select.disabled = true;
        try {
            if (await chooseLanguage(code)) localStorage.setItem(preference, code);
        } catch { /* The current selection still applies without storage. */ }
        finally { select.disabled = false; }
    });

    return {ready, translate, setMessage, setAttribute};
};
