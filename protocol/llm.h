// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
// See LICENSES/MIT.txt for the full license text.

#pragma once

#include "jsonutility.h"

namespace cici {

// IPC failures use error.code. Successful inference returns body.stopReason.
enum class LLMError : uint32_t {
    None = 0,
    Busy = 1,
    InvalidRequest = 2,
    AlreadyLoaded = 4,
    LoadFailed = 5,
    UnknownMethod = 6,
    Cancelled = 7,
    NotLoaded = 8,
    Timeout = 9,
    ContextOverflow = 10,
    InferFailed = 11,
    ServiceError = 12,
    SendFailed = 13,
    InvalidToolCall = 14
};

enum class LLMStopReason : uint32_t {
    None = 0,
    Stop = 1,
    Length = 2,
    ToolCalls = 3
};

enum class LLMRole { System, User, Assistant, Tool };
enum class LLMContentType { Text, Image, Video };

struct LLMContent {
    LLMContentType type = LLMContentType::Text;
    std::u8string value;  // Text or a local file path.
    int64_t startUs = 0;
    int64_t endUs = -1;  // Video only, exclusive. -1 means EOF.
};

struct LLMTool {
    std::u8string name;
    std::u8string description;
    nlohmann::json parameters;
};

struct LLMToolCall {
    std::u8string id;
    std::u8string name;
    nlohmann::json arguments;
};

struct LLMMessage {
    LLMRole role = LLMRole::User;
    std::vector<LLMContent> content;
    std::vector<LLMToolCall> toolCalls;
    std::u8string toolCallId;
};

struct LLMRequest {
    std::vector<LLMMessage> messages;
    std::vector<LLMTool> tools;
    uint32_t maxTokens = 256;
    uint32_t timeoutMs = 0;
    float temperature = 0.0f;
    float topP = 0.9f;
    uint32_t seed = 42;
};

struct LLMResult {
    LLMError errorCode = LLMError::None;
    std::u8string errorMessage;
    std::u8string text;
    std::vector<LLMToolCall> toolCalls;
    LLMStopReason stopReason = LLMStopReason::None;
    uint32_t promptTokens = 0;  // Includes cachedTokens.
    uint32_t cachedTokens = 0;
    uint32_t generatedTokens = 0;

    bool ok() const {
        return errorCode == LLMError::None;
    }
};

inline void to_json(nlohmann::json& j, const LLMContent& part) {
    j = {{"type", part.type}, {"value", to_char(part.value)}};
    if (part.type == LLMContentType::Video) {
        j["startUs"] = part.startUs;
        j["endUs"] = part.endUs;
    }
}

inline void to_json(nlohmann::json& j, const LLMTool& tool) {
    j = {{"name", to_char(tool.name)}, {"description", to_char(tool.description)}, {"parameters", tool.parameters}};
}

inline void to_json(nlohmann::json& j, const LLMToolCall& call) {
    j = {{"id", to_char(call.id)}, {"name", to_char(call.name)}, {"arguments", call.arguments}};
}

inline void to_json(nlohmann::json& j, const LLMMessage& msg) {
    j = {{"role", msg.role}, {"content", msg.content}};
    if (!msg.toolCalls.empty()) {
        j["toolCalls"] = msg.toolCalls;
    }
    if (!msg.toolCallId.empty()) {
        j["toolCallId"] = to_char(msg.toolCallId);
    }
}

inline void to_json(nlohmann::json& j, const LLMRequest& req) {
    j = {{"messages", req.messages}, {"tools", req.tools}, {"maxTokens", req.maxTokens},
         {"timeoutMs", req.timeoutMs}, {"temperature", req.temperature}, {"topP", req.topP}, {"seed", req.seed}};
}

inline void to_json(nlohmann::json& j, const LLMResult& result) {
    j = {{"text", to_char(result.text)}, {"toolCalls", result.toolCalls}, {"stopReason", result.stopReason},
         {"promptTokens", result.promptTokens}, {"cachedTokens", result.cachedTokens},
         {"generatedTokens", result.generatedTokens}};
}

inline bool readToolCalls(const nlohmann::json& body, std::vector<LLMToolCall>& calls) {
    using namespace JsonUtility;
    if (body.contains("toolCalls") && !body["toolCalls"].is_array()) {
        return false;
    }
    for (const auto& item : arrayAt(body, u8"toolCalls")) {
        auto& call = calls.emplace_back();
        call.id = u8StringAt(item, u8"id");
        call.name = u8StringAt(item, u8"name");
        if (call.id.empty() || call.name.empty() || !item.contains("arguments") || !item["arguments"].is_object()) {
            return false;
        }
        call.arguments = item["arguments"];
    }
    return true;
}

inline bool readLLMRequest(const nlohmann::json& body, LLMRequest& req) {
    using namespace JsonUtility;
    req = {};
    for (const auto& item : arrayAt(body, u8"messages")) {
        const auto role = uintAt(item, u8"role", UINT32_MAX);
        if (role > static_cast<uint32_t>(LLMRole::Tool) || !item.contains("content") || !item["content"].is_array()) {
            return false;
        }
        auto& msg = req.messages.emplace_back();
        msg.role = static_cast<LLMRole>(role);
        msg.toolCallId = u8StringAt(item, u8"toolCallId");
        if (!readToolCalls(item, msg.toolCalls) || (!msg.toolCalls.empty() && msg.role != LLMRole::Assistant) ||
            (msg.role == LLMRole::Tool) != !msg.toolCallId.empty()) {
            return false;
        }
        for (const auto& content : item["content"]) {
            const auto type = uintAt(content, u8"type", UINT32_MAX);
            if (type > static_cast<uint32_t>(LLMContentType::Video) || !content.contains("value") ||
                !content["value"].is_string()) {
                return false;
            }
            auto& part = msg.content.emplace_back();
            part.type = static_cast<LLMContentType>(type);
            part.value = u8StringAt(content, u8"value");
            if (part.type == LLMContentType::Video) {
                part.startUs = int64At(content, u8"startUs");
                part.endUs = int64At(content, u8"endUs", -1);
                if (part.startUs < 0 || (part.endUs != -1 && part.endUs <= part.startUs)) {
                    return false;
                }
            }
        }
    }
    if (body.contains("tools") && !body["tools"].is_array()) {
        return false;
    }
    for (const auto& item : arrayAt(body, u8"tools")) {
        auto& tool = req.tools.emplace_back();
        tool.name = u8StringAt(item, u8"name");
        tool.description = u8StringAt(item, u8"description");
        if (tool.name.empty() || !item.contains("parameters") || !item["parameters"].is_object()) {
            return false;
        }
        tool.parameters = item["parameters"];
    }
    req.maxTokens = uintAt(body, u8"maxTokens", req.maxTokens);
    req.timeoutMs = uintAt(body, u8"timeoutMs");
    req.seed = uintAt(body, u8"seed", req.seed);
    if (body.contains("temperature")) {
        req.temperature = floatAt(body, u8"temperature", -1);
    }
    if (body.contains("topP")) {
        req.topP = floatAt(body, u8"topP", -1);
    }
    return !req.messages.empty() && req.temperature >= 0 && req.temperature <= 2 && req.topP > 0 && req.topP <= 1;
}

inline bool readLLMResult(const nlohmann::json& body, LLMResult& result) {
    using namespace JsonUtility;
    result = {};
    result.text = u8StringAt(body, u8"text");
    result.stopReason = static_cast<LLMStopReason>(uintAt(body, u8"stopReason"));
    result.promptTokens = uintAt(body, u8"promptTokens");
    result.cachedTokens = uintAt(body, u8"cachedTokens");
    result.generatedTokens = uintAt(body, u8"generatedTokens");
    return readToolCalls(body, result.toolCalls);
}

}  // namespace cici
