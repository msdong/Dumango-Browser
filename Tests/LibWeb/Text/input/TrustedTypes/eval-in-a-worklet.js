globalThis.port.onmessage = () => {
    const attempt = compile => {
        try {
            compile();
            return "ran";
        } catch (error) {
            return error.name;
        }
    };
    globalThis.port.postMessage(`eval: ${attempt(() => eval("1"))}, Function: ${attempt(() => new Function("1"))}`);
};
