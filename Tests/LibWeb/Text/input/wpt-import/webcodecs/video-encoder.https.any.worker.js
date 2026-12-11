
self.GLOBAL = {
  isWindow: function() { return false; },
  isWorker: function() { return true; },
  isShadowRealm: function() { return false; },
};
importScripts("/resources/testharness.js");
importScripts("/common/media.js")
importScripts("/webcodecs/utils.js")
importScripts("/webcodecs/video-encoder-utils.js")
importScripts("/webcodecs/video-encoder.https.any.js");
done();
