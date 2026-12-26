# Release History

## 1.0.0-beta.6 (Unreleased)

### Features Added

### Breaking Changes

### Bugs Fixed

- Fixed `ClaimOwnership` silently ignoring storage errors such as `LeaseIdMissing`.

### Other Changes

## 1.0.0-beta.5 (2026-11-06)

### Other Changes

- Updated the minimum dependencies to `azure-core-amqp-cpp` `1.0.0-beta.14` and `azure-messaging-eventhubs-cpp` `1.0.0-beta.16`. This release updates dependencies only.

## 1.0.0-beta.4 (2026-08-18)

### Other Changes

- No public changes in this release.

## 1.0.0-beta.2 (2026-05-15)

### Breaking Changes

- Changed type of EventHubs Offset from `std::int64_t` to `std::string`.

## 1.0.0-beta.1 (2023-10-10)

### Features Added

- Initial release. Split from the `azure-messaging-eventubs-cpp` package.
