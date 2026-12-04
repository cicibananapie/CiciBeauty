// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT

#include "jsonutility.h"

#include <cstdlib>
#include <iostream>

using Json = nlohmann::json;
using namespace JsonUtility;

namespace {
int checks = 0;
void require(bool condition, const char* message) {
    ++checks;
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

Json operation(const char* name, const char* path, Json value) {
    return Json::array({{{"op", name}, {"path", path}, {"value", std::move(value)}}});
}

void rejected(const Json& original, const Json& patch) {
    auto config = original;
    require(!Patch::apply(config, patch), "invalid patch accepted");
    require(config == original, "failed patch changed original configuration");
}

void testCreation() {
    auto config = Json::object();
    require(Patch::apply(config, Patch::add(u8"/spEffects/categories/0/selected", 1300002)),
            "missing object/array parents");
    require(config == Json{{"spEffects", {{"categories", Json::array({{{"selected", 1300002}}})}}}},
            "wrong created array structure");

    config = {{"spEffects", {{"categories", Json::array()}}}};
    require(Patch::apply(config, Patch::add(u8"/spEffects/categories/2/selected", 1300002)),
            "grow existing empty array");
    require(config["spEffects"]["categories"] == Json::array({Json::object(), Json::object(),
                                                            {{"selected", 1300002}}}),
            "wrong intermediate array elements");

    config = Json::object();
    require(Patch::apply(config, Patch::add(u8"/aiEffects/selections/50000/778", 1200003)),
            "numeric object ID path");
    require(config["aiEffects"]["selections"].is_object() &&
            config["aiEffects"]["selections"]["50000"].is_object() &&
            config["aiEffects"]["selections"]["50000"]["778"] == 1200003,
            "numeric IDs incorrectly became arrays");

    config = Json::object();
    require(Patch::apply(config, Patch::add(u8"/aiEffects/categories/0/actionGroups/1/selected", 1200003)),
            "nested configuration arrays");
    require(config["aiEffects"]["categories"][0]["actionGroups"].is_array(), "nested array type");

    config = Json::object();
    require(Patch::apply(config, Patch::add(u8"/bodyShaping/solutions/0/manual/zones/2/sliders/1/value", 60)),
            "deep body-shaping arrays");
    require(config["bodyShaping"]["solutions"][0]["manual"]["zones"][2]["sliders"][1]["value"] == 60,
            "deep value missing");

    config = Json::object();
    require(Patch::apply(config, Patch::add(u8"/beauty/solutions/-", Json{{"whiteness", 30}})),
            "append to missing solutions array");
    require(config["beauty"]["solutions"] == Json::array({{{"whiteness", 30}}}), "wrong appended solution");
}

void testSequentialOperations() {
    Json config = {{"array", Json::array({10, 20, 30})}};
    auto patch = Patch::remove(u8"/array/0");
    Patch::appendAdd(patch, u8"/array/1", 99);
    require(Patch::apply(config, patch), "remove then insert");
    require(config["array"] == Json::array({20, 99, 30}), "array add must insert, not overwrite");

    config = Json::object();
    patch = Patch::add(u8"/a", Json{{"b", 1}});
    Patch::appendRemove(patch, u8"/a/b");
    require(Patch::apply(config, patch) && config == Json{{"a", Json::object()}},
            "remove must see preceding add in the same patch");

    patch = Patch::remove(u8"/missing/child");
    Patch::appendRemove(patch, u8"/a/absent");
    require(Patch::apply(config, patch), "missing remove should be idempotent");
    require(Patch::apply(config, operation("replace", "/a", Json{{"b", 7}})), "replace existing");
    require(Patch::apply(config, operation("test", "/a/b", 7)), "test equal value");

    patch = Json::array({{{"op", "copy"}, {"from", "/a"}, {"path", "/copy"}},
                         {{"op", "move"}, {"from", "/copy/b"}, {"path", "/moved"}}});
    require(Patch::apply(config, patch), "copy and move");
    require(config["a"]["b"] == 7 && config["copy"].empty() && config["moved"] == 7,
            "copy/move result");

    config = {{"array", Json::array({10, 20, 30})}};
    patch = Json::array({{{"op", "move"}, {"from", "/array/0"}, {"path", "/array/2"}}});
    require(Patch::apply(config, patch) && config["array"] == Json::array({20, 30, 10}),
            "move must resolve destination after removal");

    config = Json::object();
    require(Patch::apply(config, Patch::add(u8"/a~1b/~0key/", 3)), "escaped pointer and empty key");
    require(config["a/b"]["~key"][""] == 3, "wrong pointer decoding");
    require(Patch::apply(config, Patch::add(u8"", Json{{"root", true}})) && config == Json{{"root", true}},
            "object root replacement");
}

void testFailures() {
    const Json original = {{"keep", 42}, {"array", Json::array({1, 2})},
                           {"scalar", 5}, {"null", nullptr}};
    rejected(original, Json::object());
    rejected(original, Json::array({7}));
    rejected(original, Json::array({{{"path", "/a"}}}));
    rejected(original, Json::array({{{"op", 7}, {"path", "/a"}}}));
    rejected(original, Json::array({{{"op", "add"}, {"path", 7}, {"value", 1}}}));
    rejected(original, Json::array({{{"op", "add"}, {"path", "/a"}}}));
    rejected(original, operation("unknown", "/a", 1));
    rejected(original, operation("add", "a", 1));
    rejected(original, operation("add", "/a~", 1));
    rejected(original, operation("add", "/a~2b", 1));
    rejected(original, operation("add", "/array/01", 1));
    rejected(original, operation("add", "/array/+1", 1));
    rejected(original, operation("add", "/array/-1", 1));
    rejected(original, operation("add", "/array/184467440737095516160", 1));
    rejected(original, operation("add", "/array/5", 1));
    rejected(original, operation("add", "/array/-/child", 1));
    rejected(original, operation("add", "/scalar/child", 1));
    rejected(original, operation("add", "/null/child", 1));
    rejected(original, operation("replace", "/missing", 1));
    rejected(original, operation("replace", "/array/2", 1));
    rejected(original, operation("test", "/keep", 1));
    rejected(original, operation("test", "/missing", 1));
    rejected(original, Patch::remove(u8"/array/-"));
    rejected(original, Patch::remove(u8"/scalar/child"));
    rejected(original, Patch::remove(u8""));
    rejected(original, operation("add", "", nullptr));
    rejected(original, Json::array({{{"op", "copy"}, {"path", "/a"}}}));
    rejected(original, Json::array({{{"op", "move"}, {"from", "/keep"}, {"path", "/keep/child"}}}));
    rejected(original, Json::array({{{"op", "copy"}, {"from", "/missing"}, {"path", "/a"}}}));
    rejected(original, Json::array({{{"op", "move"}, {"from", "/array/0"}, {"path", "/scalar/x"}}}));
    rejected(original, operation("add", "/spEffects/categories/1000000000/selected", 1));
    // All preceding successful operations and automatic parent creation must roll back.
    auto patch = Patch::add(u8"/spEffects/categories/0/selected", 1300002);
    patch.push_back({{"op", "replace"}, {"path", "/missing"}, {"value", 1}});
    rejected(original, patch);
    auto scalar = Json(1);
    require(!Patch::apply(scalar, Json::array()) && scalar == 1, "non-object settings rejected");
    auto config = original;
    require(Patch::apply(config, Json::array()) && config == original, "empty patch");
}
} // namespace

int main() {
    testCreation();
    testSequentialOperations();
    testFailures();
    std::cout << "PASS: " << checks << " JSON patch checks (JSON exceptions disabled)\n";
}
