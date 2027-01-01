// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#pragma once

#include "call.h"

namespace cici::protocol {

enum class ObsError : uint32_t {
    None = 0,
    InvalidArgument = 1,
    MethodNotFound = 2,
    InstanceNotFound = 3,
    ImageLoadFailed = 4,
    HelperLaunchFailed = 5,
    PreviewNotAvailable = 6,
    SubscriptionRefreshFailed = 7,
    PermissionDenied = 8,
    PreviewOpenFailed = 9
};

inline CallResult obsError(ObsError code, std::string message) {
    return {CallStatus::RemoteError, {}, static_cast<uint32_t>(code), std::move(message)};
}

} // namespace cici::protocol
