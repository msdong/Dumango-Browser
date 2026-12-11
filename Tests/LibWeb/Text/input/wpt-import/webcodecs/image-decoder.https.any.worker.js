
self.GLOBAL = {
  isWindow: function() { return false; },
  isWorker: function() { return true; },
  isShadowRealm: function() { return false; },
};
importScripts("/resources/testharness.js");
importScripts("/webcodecs/image-decoder-utils.js")
importScripts("/webcodecs/image-decoder.https.any.js");
done();
