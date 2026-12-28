var Clay = require('@rebble/clay');
var clayConfig = require('./config.json');
var DELIVERY_FAILED_KEY = 'buzz-delivery-failed';

function deliveryFailed() {
  return localStorage.getItem(DELIVERY_FAILED_KEY) === '1';
}

function setDeliveryFailed(failed) {
  if (failed) {
    localStorage.setItem(DELIVERY_FAILED_KEY, '1');
  } else {
    localStorage.removeItem(DELIVERY_FAILED_KEY);
  }
}

function customClay(minified) {
  var clay = this;

  clay.on(clay.EVENTS.AFTER_BUILD, function() {
    var interval = clay.getItemByMessageKey('INTERVAL_MINUTES');
    var milestones = clay.getItemByMessageKey('MILESTONE_COUNT');
    var shortPulse = clay.getItemByMessageKey('SHORT_PULSE_MS');
    var longPulse = clay.getItemByMessageKey('LONG_PULSE_MS');
    var duration = clay.getItemById('session-duration');
    var deliveryError = clay.getItemById('delivery-error');

    if (clay.meta.userData.deliveryFailed) {
      deliveryError.show();
    } else {
      deliveryError.hide();
    }

    var longMin = 100;
    var longStep = 20;
    var shortMax = 200;
    var shortStep = 10;

    function updateDuration() {
      var minutes = interval.get() * milestones.get();
      duration.set('Session duration: ' + minutes +
                   (minutes === 1 ? ' minute' : ' minutes'));
    }

    function nextLongAbove(shortValue) {
      return Math.ceil(Math.max(longMin, shortValue + 1) / longStep) * longStep;
    }

    function maxShortBelow(longValue) {
      return Math.floor(Math.min(shortMax, longValue - 1) / shortStep) * shortStep;
    }

    function adjustLong() {
      if (shortPulse.get() >= longPulse.get()) {
        longPulse.set(nextLongAbove(shortPulse.get()));
      }
    }

    function adjustShort() {
      if (longPulse.get() <= shortPulse.get()) {
        shortPulse.set(maxShortBelow(longPulse.get()));
      }
    }

    shortPulse.on('change', adjustLong);
    longPulse.on('change', adjustShort);
    interval.on('input change', updateDuration);
    milestones.on('input change', updateDuration);

    adjustLong();
    adjustShort();
    updateDuration();
  });
}

var clay = new Clay(clayConfig, customClay, { autoHandleEvents: false });
var latestSaveId = 0;

Pebble.addEventListener('showConfiguration', function() {
  clay.meta.userData = { deliveryFailed: deliveryFailed() };
  Pebble.openURL(clay.generateUrl());
});

Pebble.addEventListener('webviewclosed', function(e) {
  if (!e || !e.response) {
    return;
  }
  var dict = clay.getSettings(e.response);
  var saveId = ++latestSaveId;
  Pebble.sendAppMessage(dict, function() {
    if (saveId !== latestSaveId) {
      return;
    }
    setDeliveryFailed(false);
  }, function(error) {
    if (saveId !== latestSaveId) {
      return;
    }
    setDeliveryFailed(true);
    console.log('Failed to send settings to watch');
    console.log(JSON.stringify(error));
  });
});
