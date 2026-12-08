/*
 * Overrides for Emscripten's local-time conversions.
 *
 * The upstream versions build dates with `new Date(year, ...)`, which treats
 * years 0-99 as 1900-1999, so `mktime` turned 0099-01-02 into 1999-01-02.
 * The Gregorian calendar repeats every 400 years, so such years are built
 * 400 years later and shifted back.
 */
addToLibrary({
  $kronosLocalDate: (year, mon, mday, hour, min, sec) => {
    var shift = year >= 0 && year < 100 ? 400 : 0;
    var date = new Date(year + shift, mon, mday, hour, min, sec, 0);
    if (shift) {
      date.setFullYear(date.getFullYear() - shift);
    }
    return date;
  },

  // Whether `date` falls in daylight saving time, and the zone has any.
  $kronosIsDst__deps: ['$kronosLocalDate'],
  $kronosIsDst: (date) => {
    var year = date.getFullYear();
    var winterOffset = kronosLocalDate(year, 0, 1, 0, 0, 0).getTimezoneOffset();
    var summerOffset = kronosLocalDate(year, 6, 1, 0, 0, 0).getTimezoneOffset();
    return {
      any: summerOffset != winterOffset,
      // DST is in December in the south.
      dstOffset: Math.min(winterOffset, summerOffset),
      nonDstOffset: Math.max(winterOffset, summerOffset),
    };
  },

  _mktime_js__i53abi: true,
  _mktime_js__deps: ['$ydayFromDate', '$kronosLocalDate', '$kronosIsDst'],
  _mktime_js: (tmPtr) => {
    var date = kronosLocalDate(
        {{{ makeGetValue('tmPtr', C_STRUCTS.tm.tm_year, 'i32') }}} + 1900,
        {{{ makeGetValue('tmPtr', C_STRUCTS.tm.tm_mon, 'i32') }}},
        {{{ makeGetValue('tmPtr', C_STRUCTS.tm.tm_mday, 'i32') }}},
        {{{ makeGetValue('tmPtr', C_STRUCTS.tm.tm_hour, 'i32') }}},
        {{{ makeGetValue('tmPtr', C_STRUCTS.tm.tm_min, 'i32') }}},
        {{{ makeGetValue('tmPtr', C_STRUCTS.tm.tm_sec, 'i32') }}});
    if (isNaN(date.getTime())) {
      return -1;
    }

    // tm_isdst disambiguates the repeated hour when clocks go back; -1 asks
    // for the guess Date() made.
    var dst = {{{ makeGetValue('tmPtr', C_STRUCTS.tm.tm_isdst, 'i32') }}};
    var guessedOffset = date.getTimezoneOffset();
    var zone = kronosIsDst(date);
    if (dst < 0) {
      dst = Number(zone.any && zone.dstOffset == guessedOffset);
    } else if ((dst > 0) != (zone.dstOffset == guessedOffset)) {
      var trueOffset = dst > 0 ? zone.dstOffset : zone.nonDstOffset;
      date.setTime(date.getTime() + (trueOffset - guessedOffset) * 60000);
      if (isNaN(date.getTime())) {
        return -1;
      }
    }

    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_isdst, 'dst', 'i32') }}};
    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_wday, 'date.getDay()', 'i32') }}};
    var yday = ydayFromDate(date)|0;
    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_yday, 'yday', 'i32') }}};
    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_sec, 'date.getSeconds()', 'i32') }}};
    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_min, 'date.getMinutes()', 'i32') }}};
    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_hour, 'date.getHours()', 'i32') }}};
    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_mday, 'date.getDate()', 'i32') }}};
    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_mon, 'date.getMonth()', 'i32') }}};
    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_year, 'date.getFullYear()-1900', 'i32') }}};

    return date.getTime() / 1000;
  },

  _localtime_js__i53abi: true,
  _localtime_js__deps: ['$ydayFromDate', '$kronosIsDst'],
  _localtime_js: (time, tmPtr) => {
    var date = new Date(time * 1000);
    if (isNaN(date.getTime())) {
      return 1;
    }
    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_sec, 'date.getSeconds()', 'i32') }}};
    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_min, 'date.getMinutes()', 'i32') }}};
    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_hour, 'date.getHours()', 'i32') }}};
    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_mday, 'date.getDate()', 'i32') }}};
    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_mon, 'date.getMonth()', 'i32') }}};
    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_year, 'date.getFullYear()-1900', 'i32') }}};
    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_wday, 'date.getDay()', 'i32') }}};
    var yday = ydayFromDate(date)|0;
    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_yday, 'yday', 'i32') }}};
    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_gmtoff, '-(date.getTimezoneOffset() * 60)', LONG_TYPE) }}};
    var zone = kronosIsDst(date);
    var dst = (zone.any && date.getTimezoneOffset() == zone.dstOffset)|0;
    {{{ makeSetValue('tmPtr', C_STRUCTS.tm.tm_isdst, 'dst', 'i32') }}};
    return 0;
  },
});
