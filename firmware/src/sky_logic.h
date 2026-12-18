#pragma once

#include <math.h>
#include <stdint.h>

namespace worker_clock_saver {

constexpr double kSolarPi = 3.14159265358979323846;
constexpr int kCelestialPathMinX = 12;
constexpr int kCelestialPathMaxX = 308;
constexpr int kCelestialArcTopY = 18;
constexpr int kCelestialArcBottomY = 58;
constexpr int kSolarDigitTopY = 70;
constexpr int kSunVerticalExtent = 10;
static_assert(kCelestialArcBottomY + kSunVerticalExtent < kSolarDigitTopY,
              "Celestial sprites must remain above the solar clock digits");

struct SolarTimes {
  bool valid;
  int sunriseMinute;
  int sunsetMinute;
};

inline double smoothStep01(double value) {
  if (!isfinite(value)) return 0.0;
  if (value < 0.0) value = 0.0;
  if (value > 1.0) value = 1.0;
  return value * value * (3.0 - 2.0 * value);
}

// Fade the twilight palette in and out with zero slope at both window edges.
inline double twilightWeight(double minute, int eventMinute,
                             double windowMinutes) {
  if (!isfinite(minute) || !isfinite(windowMinutes) || windowMinutes <= 0.0)
    return 0.0;
  const double distance = fabs(minute - eventMinute);
  if (distance >= windowMinutes) return 0.0;
  return smoothStep01(1.0 - distance / windowMinutes);
}

inline uint16_t blendRgb565(uint16_t from, uint16_t to, double weight) {
  if (!isfinite(weight)) weight = 0.0;
  if (weight < 0.0) weight = 0.0;
  if (weight > 1.0) weight = 1.0;
  const int fromRed = (from >> 11) & 0x1F;
  const int fromGreen = (from >> 5) & 0x3F;
  const int fromBlue = from & 0x1F;
  const int toRed = (to >> 11) & 0x1F;
  const int toGreen = (to >> 5) & 0x3F;
  const int toBlue = to & 0x1F;
  const uint16_t red = static_cast<uint16_t>(lround(fromRed + (toRed - fromRed) * weight));
  const uint16_t green = static_cast<uint16_t>(lround(fromGreen + (toGreen - fromGreen) * weight));
  const uint16_t blue = static_cast<uint16_t>(lround(fromBlue + (toBlue - fromBlue) * weight));
  return static_cast<uint16_t>((red << 11) | (green << 5) | blue);
}

inline int positiveMinuteModulo(int value) {
  int result = value % 1440;
  return result < 0 ? result + 1440 : result;
}

// A shallow arc centered entirely above the solar clock digit area.
inline int celestialArcY(double progress) {
  if (!isfinite(progress)) progress = 0.0;
  if (progress < 0.0) progress = 0.0;
  if (progress > 1.0) progress = 1.0;
  const double height = kCelestialArcBottomY - kCelestialArcTopY;
  return kCelestialArcBottomY -
      static_cast<int>(lround(sin(kSolarPi * progress) * height));
}

// NOAA's compact sunrise/sunset approximation; timezone offset is local UTC
// offset in hours for the civil date being evaluated.
inline SolarTimes solarTimes(double latitude, double longitude, int year,
                             int month, int day, double tzHours) {
  if (!isfinite(latitude) || !isfinite(longitude) || !isfinite(tzHours) ||
      latitude < -90.0 || latitude > 90.0 || longitude < -180.0 ||
      longitude > 180.0 || month < 1 || month > 12 || day < 1 || day > 31 ||
      tzHours < -14.0 || tzHours > 14.0) {
    return {false, 0, 0};
  }

  const int n1 = (275 * month) / 9;
  const int n2 = (month + 9) / 12;
  const int n3 = 1 + (year - 4 * (year / 4) + 2) / 3;
  const int dayOfYear = n1 - n2 * n3 + day - 30;
  const double longitudeHour = longitude / 15.0;
  const double latitudeRad = latitude * kSolarPi / 180.0;

  const auto calculateEvent = [&](bool sunrise) -> double {
    const double approximateTime = dayOfYear +
        ((sunrise ? 6.0 : 18.0) - longitudeHour) / 24.0;
    const double meanAnomaly = 0.9856 * approximateTime - 3.289;
    double trueLongitude = meanAnomaly +
        1.916 * sin(meanAnomaly * kSolarPi / 180.0) +
        0.020 * sin(2.0 * meanAnomaly * kSolarPi / 180.0) + 282.634;
    trueLongitude = fmod(trueLongitude, 360.0);
    if (trueLongitude < 0.0) trueLongitude += 360.0;

    double rightAscension = atan(0.91764 * tan(trueLongitude * kSolarPi / 180.0)) *
        180.0 / kSolarPi;
    rightAscension = fmod(rightAscension, 360.0);
    if (rightAscension < 0.0) rightAscension += 360.0;
    rightAscension += floor(trueLongitude / 90.0) * 90.0 -
                      floor(rightAscension / 90.0) * 90.0;
    rightAscension /= 15.0;

    const double sinDeclination = 0.39782 * sin(trueLongitude * kSolarPi / 180.0);
    const double cosDeclination = cos(asin(sinDeclination));
    const double cosHourAngle =
        (cos(90.833 * kSolarPi / 180.0) -
         sinDeclination * sin(latitudeRad)) /
        (cosDeclination * cos(latitudeRad));
    if (cosHourAngle < -1.0 || cosHourAngle > 1.0) return NAN;

    const double hourAngle = sunrise
        ? (360.0 - acos(cosHourAngle) * 180.0 / kSolarPi) / 15.0
        : (acos(cosHourAngle) * 180.0 / kSolarPi) / 15.0;
    const double utcHours = hourAngle + rightAscension -
        0.06571 * approximateTime - 6.622 - longitudeHour;
    double localHours = fmod(utcHours + tzHours + 48.0, 24.0);
    if (localHours < 0.0) localHours += 24.0;
    return localHours * 60.0;
  };

  const double sunrise = calculateEvent(true);
  const double sunset = calculateEvent(false);
  if (!isfinite(sunrise) || !isfinite(sunset)) return {false, 0, 0};
  return {true, positiveMinuteModulo(static_cast<int>(lround(sunrise))),
          positiveMinuteModulo(static_cast<int>(lround(sunset)))};
}

inline int sunPositionMinute(double minute, int sunrise, int sunset) {
  if (sunset <= sunrise || minute >= sunset) return kCelestialPathMaxX;
  if (minute <= sunrise) return kCelestialPathMinX;
  return kCelestialPathMinX + static_cast<int>(lround(
      (minute - sunrise) * (kCelestialPathMaxX - kCelestialPathMinX) /
      (sunset - sunrise)));
}

inline int moonPositionMinute(double minute, int sunset, int nextSunrise) {
  const int duration = positiveMinuteModulo(nextSunrise - sunset);
  if (duration == 0) return kCelestialPathMinX;
  double elapsed = fmod(minute - sunset, 1440.0);
  if (elapsed < 0.0) elapsed += 1440.0;
  if (elapsed >= duration) return kCelestialPathMaxX;
  return kCelestialPathMinX + static_cast<int>(lround(
      elapsed * (kCelestialPathMaxX - kCelestialPathMinX) / duration));
}

}  // namespace worker_clock_saver
