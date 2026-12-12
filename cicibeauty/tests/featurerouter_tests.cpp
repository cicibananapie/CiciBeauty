// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: GPL-2.0-or-later
// See LICENSES/GPL-2.0-or-later.txt for the full license text.

#include <cstdlib>
#include <iostream>
#include <string>

#include "cicibase.h"
#include "log.h"
#include "misc.h"
#include "binarymsg.h"
#include "protocol/update_common.h"
#include "router/featurerouter.h"

namespace {

int gFailures = 0;

void check(bool condition, const char* expr, int line) {
    if (!condition) {
        std::cerr << "FAIL line " << line << ": " << expr << std::endl;
        ++gFailures;
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

void testParseValidRoutes() {
    using CiciRoute::FeatureRoute;
    using CiciRoute::parseFeatureRoute;

    {
        FeatureRoute route;
        CHECK(parseFeatureRoute(u8"cici://settings", route));
        CHECK(route.isValid());
        CHECK(route.domain == u8"settings");
        CHECK(route.pathSegments.empty());
        CHECK(route.query.empty());
    }

    {
        FeatureRoute route;
        CHECK(parseFeatureRoute(u8"cici://settings/lens_effect/camera_movement/", route));
        CHECK(route.domain == u8"settings");
        CHECK(route.pathSegments.size() == 2);
        CHECK(route.pathSegments[0] == u8"lens_effect");
        CHECK(route.pathSegments[1] == u8"camera_movement");
        CHECK(route.query.empty());
    }

    {
        FeatureRoute route;
        CHECK(parseFeatureRoute(u8"cici://settings/beauty?effect_id=1470001&tab=face&bad_num=abc", route));
        CHECK(route.domain == u8"settings");
        CHECK(route.pathSegments.size() == 1);
        CHECK(route.pathSegments[0] == u8"beauty");
        CHECK(route.queryValue(u8"effect_id") == u8"1470001");
        CHECK(route.queryValue(u8"tab") == u8"face");
        CHECK(route.queryValue(u8"missing").empty());
        const auto id = route.queryUInt64(u8"effect_id");
        CHECK(id.has_value() && *id == 1470001ULL);
        CHECK(!route.queryUInt64(u8"bad_num").has_value());
        CHECK(!route.queryUInt64(u8"missing").has_value());
    }

    {
        FeatureRoute route;
        CHECK(parseFeatureRoute(u8"  CICI://Settings/Lens_Effect/Basic?Effect_Id=42  ", route));
        CHECK(route.domain == u8"settings");
        CHECK(route.pathSegments.size() == 2);
        CHECK(route.pathSegments[0] == u8"lens_effect");
        CHECK(route.pathSegments[1] == u8"basic");
        CHECK(route.queryValue(u8"effect_id") == u8"42");
        const auto id = route.queryUInt64(u8"effect_id");
        CHECK(id.has_value() && *id == 42ULL);
    }

    {
        FeatureRoute route;
        CHECK(parseFeatureRoute(u8"cici://settings/filter?name=hello%20world%2B1&empty=", route));
        CHECK(route.queryValue(u8"name") == u8"hello world+1");
        CHECK(route.queryValue(u8"empty").empty());
    }
}

void testParseInvalidRoutes() {
    using CiciRoute::FeatureRoute;
    using CiciRoute::parseFeatureRoute;

    FeatureRoute route;
    CHECK(!parseFeatureRoute(u8"", route));
    CHECK(!parseFeatureRoute(u8"   ", route));
    CHECK(!parseFeatureRoute(u8"http://settings/basic", route));
    CHECK(!parseFeatureRoute(u8"cici://", route));
    CHECK(!parseFeatureRoute(u8"cici:///basic", route));
    CHECK(!parseFeatureRoute(u8"cici://set tings/basic", route));
    CHECK(!parseFeatureRoute(u8"cici://settings/a$b", route));
    CHECK(!parseFeatureRoute(u8"cici://settings/basic?a=%ZZ", route));
    CHECK(!parseFeatureRoute(u8"cici://settings/basic?a=%2", route));
    CHECK(!parseFeatureRoute(u8"cici://settings/basic?=1", route));
    CHECK(!parseFeatureRoute(u8"cici://settings/basic\n", route));
    CHECK(!parseFeatureRoute(u8"cici://settings/basic\r", route));

    std::u8string tooLong = u8"cici://settings/";
    tooLong.append(1024, u8'a');
    CHECK(!parseFeatureRoute(tooLong, route));
}

void testRouterDispatchAndDefer() {
    using CiciRoute::FeatureRoute;
    using CiciRoute::FeatureRouter;

    FeatureRouter router;
    bool ready = true;
    int callCount = 0;
    std::u8string lastPage;

    router.registerHandler(u8"settings", [&](const FeatureRoute& route) -> bool {
        ++callCount;
        if (!ready) {
            return false;
        }
        lastPage = route.pathSegments.empty() ? std::u8string() : route.pathSegments[0];
        return true;
    });

    // Immediate dispatch
    CHECK(router.navigate(u8"cici://settings/keying", u8"test"));
    CHECK(callCount == 1);
    CHECK(lastPage == u8"keying");
    CHECK(!router.hasPending());

    // Invalid URI
    CHECK(!router.navigate(u8"https://example.com", u8"test"));
    CHECK(callCount == 1);
    CHECK(!router.hasPending());

    // Unknown domain
    CHECK(!router.navigate(u8"cici://unknown/foo", u8"test"));
    CHECK(callCount == 1);
    CHECK(!router.hasPending());

    // Deferred dispatch
    ready = false;
    CHECK(router.navigate(u8"cici://settings/lens_effect", u8"update_notice"));
    CHECK(callCount == 2);
    CHECK(router.hasPending());

    // Still not ready on flush
    router.flushPending();
    CHECK(callCount == 3);
    CHECK(router.hasPending());

    // Overwrite pending with newer route
    CHECK(router.navigate(u8"cici://settings/beauty", u8"update_notice"));
    CHECK(callCount == 4);
    CHECK(router.hasPending());

    // Become ready and flush
    ready = true;
    router.flushPending();
    CHECK(callCount == 5);
    CHECK(lastPage == u8"beauty");
    CHECK(!router.hasPending());

    // Flush with nothing pending is a no-op
    router.flushPending();
    CHECK(callCount == 5);

    // Clear pending
    ready = false;
    CHECK(router.navigate(u8"cici://settings/filter", u8"test"));
    CHECK(router.hasPending());
    router.clearPending();
    CHECK(!router.hasPending());
}

void testUpdateNoticeMsgPackUnpack() {
    // Round-trip with actionRoute set
    {
        UpdateNoticeMsg src;
        src.setVersion(u8"1.2.0");
        src.type_ = UpdateType::SilentUpdate;
        src.setActionRoute(u8"cici://settings/lens_effect/basic");

        BinaryPack pack;
        src.toBinary(pack);
        UpdateNoticeMsg dst;
        CHECK(dst.fromBinary(pack));
        CHECK(dst.version() == u8"1.2.0");
        CHECK(dst.actionRoute() == u8"cici://settings/lens_effect/basic");
    }

    // Round-trip with empty actionRoute
    {
        UpdateNoticeMsg src;
        src.setVersion(u8"1.2.0");
        src.setActionRoute(u8"");

        BinaryPack pack;
        src.toBinary(pack);
        UpdateNoticeMsg dst;
        dst.setActionRoute(u8"cici://settings/basic");
        CHECK(dst.fromBinary(pack));
        CHECK(dst.version() == u8"1.2.0");
        CHECK(dst.actionRoute().empty());
    }

    // Backwards-compatible unpack of legacy payload without actionRoute field
    {
        UpdateInfoMsg legacy;
        legacy.setVersion(u8"1.1.0");
        legacy.type_ = UpdateType::PromptedBackgroundUpdate;
        BinaryPack pack;
        legacy.toBinary(pack);

        UpdateNoticeMsg dst;
        dst.setActionRoute(u8"cici://settings/basic");
        CHECK(dst.fromBinary(pack));
        CHECK(dst.version() == u8"1.1.0");
        CHECK(dst.actionRoute().empty());
    }
}

} // namespace

int main() {
    LogImpl::instance().setLogFileName(u8"featurerouter_tests.log");
    LogImpl::instance().init();
    initCiciBase();
    testParseValidRoutes();
    testParseInvalidRoutes();
    testRouterDispatchAndDefer();
    testUpdateNoticeMsgPackUnpack();

    if (gFailures != 0) {
        std::cerr << "featurerouter_tests FAILED (" << gFailures << " failures)" << std::endl;
        return EXIT_FAILURE;
    }
    std::cout << "featurerouter_tests PASSED" << std::endl;
    return EXIT_SUCCESS;
}
