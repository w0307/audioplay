#include "Config.h"

#include <jsoncpp/json/json.h>
#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>

/*
    使用 JsonCpp 读取并校验配置，解析录音路径和 TTS 备用文案。
    全部字段校验成功后才更新运行配置，同时提供日志输出和重复日志限频功能。
*/

namespace audioplay_detail{

    using JsonValue = Json::Value;

    std::string Trim(const std::string& s){
        const auto first = s.find_first_not_of(" \t\r\n");
        return first == std::string::npos ? "" : s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
    }

    namespace{
        struct LoggingState{
            std::mutex output_mutex, throttle_mutex;
            std::map<std::string, TimePoint> times;
        };

        LoggingState& Logs(){
            static LoggingState state;
            return state;
        }
    } // namespace

    void InitializeLogging(){
        (void)Logs();
    }

    void Log(const std::string& message){
        std::lock_guard<std::mutex> lock(Logs().output_mutex);
        std::cerr << "[AudioPlay] " << message << '\n';
    }

    // 防止同一类日至重复输出，5s输出一次
    void LogThrottled(const std::string& category, const std::string& message){
        auto& state = Logs();
        std::lock_guard<std::mutex> lock(state.throttle_mutex);
        auto& times = state.times;
        // 获取当前时间，检查同类型上次输出时间是否超过 5 秒
        const auto now = Clock::now();

        auto it = times.find(category);
        if (it == times.end() || now - it->second >= std::chrono::seconds(5)){
            times[category] = now;
            Log(message);
        }
    }

    namespace{
        // 用于检查条件是否成立，如果条件不成立，就抛出异常
        void Require(bool valid, const std::string& message){
            if (!valid){
                throw std::runtime_error(message);
            }
        }

        // 从 JSON
        // 对象中读取指定字段的数值，如果字段不存在，就返回默认值；如果存在，就检查数值是否合法以及是否在允许范围内
        double Number(const JsonValue& obj, const char* key, double fallback, double lo, double hi){
            if (!obj.isMember(key)){
                return fallback;
            }
            Require(obj[key].isNumeric(), std::string(key) + " must be numeric");
            const double n = obj[key].asDouble();
            Require(std::isfinite(n) && n >= lo && n <= hi, std::string(key) + " out of range");
            return n;
        }

        // 读取 JSON 中的整数配置，并检查它是否在允许范围内
        long Integer(const JsonValue& obj, const char* key, long fallback, long lo, long hi){
            if (!obj.isMember(key)){
                return fallback;
            }
            const auto type = obj[key].type();
            Require(type == Json::intValue || type == Json::uintValue,
                    std::string(key) + " must be an integer");
            return static_cast<long>(Number(obj, key, fallback, lo, hi));
        }

        // 从 JSON 对象中读取指定字段的字符串，如果字段不存在，就返回空字符串
        std::string String(const JsonValue& obj, const char* key){
            if (!obj.isMember(key)){
                return {};
            }
            Require(obj[key].isString(), std::string(key) + " must be a string");
            return obj[key].asString();
        }

        // JsonCpp 的 asBool 会隐式接受数字，提前校验配置类型。
        bool Boolean(const JsonValue& obj, const char* key, bool fallback){
            if (!obj.isMember(key)){
                return fallback;
            }
            Require(obj[key].isBool(), std::string(key) + " must be boolean");
            return obj[key].asBool();
        }
    } // namespace

    bool LoadJsonConfig(const std::string& path, RuntimeConfig& out, std::string& error){
        try{
            // 以二进制的方式打开配置文件
            std::ifstream stream(path.c_str(), std::ios::binary);
            // 检查文件是否成功打开
            Require(stream.good(), "Cannot read config: " + path);
            // 解析 JSON 文件
            Json::CharReaderBuilder reader;
            reader["collectComments"] = false;
            reader["allowComments"] = false;
            reader["failIfExtra"] = true;
            JsonValue root;
            std::string detail;
            const std::string data(std::istreambuf_iterator<char>{stream}, {});
            const std::unique_ptr<Json::CharReader> parser(reader.newCharReader());
            if (!parser->parse(data.data(), data.data() + data.size(), &root, &detail)){
                throw std::runtime_error(detail);
            }
            const auto& doc = root;
            Require(doc.isObject(), "JSON root must be an object");
            // JsonCpp 1.7 的 failIfExtra 可能忽略根对象后的非法字符。
            const auto end = static_cast<std::size_t>(doc.getOffsetLimit());
            Require(data.find_first_not_of(" \t\r\n", end) == std::string::npos,
                    "Unexpected content after JSON root");
            // 检查 JSON 文件中是否包含 "audio"、"policy" 和 "voices" 三个对象
            for (const char* key : {"audio", "policy", "voices"}){
                Require(doc[key].isObject(), std::string(key) + " must be an object");
            }

            RuntimeConfig c; // 语音节点运行时配置

            const JsonValue& audio = doc["audio"];
            c.enabled = Boolean(audio, "enabled", c.enabled);
            c.volume = Number(audio, "volume", c.volume, 0, 1);
            c.speed = static_cast<int>(Integer(audio, "speed", c.speed, -50, 100));
            if (audio.isMember("voice")){
                c.voice = String(audio, "voice");
            }
            Require(c.voice == "Mandarin" || c.voice == "pinyin", "voice must be Mandarin or pinyin");

            const JsonValue& p = doc["policy"];
            // 默认值统一由 RuntimeConfig 提供，时间参数最长为一小时。
            const auto duration = [&p](const char* key, Milliseconds fallback, long minimum){
                return Milliseconds(Integer(p, key, fallback.count(), minimum, 3600000));
            };
            c.repeat_interval = duration("repeat_interval_ms", c.repeat_interval, 0);
            c.retry_interval = duration("retry_interval_ms", c.retry_interval, 100);
            c.low_battery_confirm = duration("low_battery_confirm_ms", c.low_battery_confirm, 0);
            c.input_timeout = duration("input_timeout_ms", c.input_timeout, 100);

            // 旧的障碍物时限只校验，不截断播报。
            if (!p.isMember("mode_prompt_enabled") && p.isMember("mode_prompt_ms")){
                c.mode_prompt_enabled = Integer(p, "mode_prompt_ms", 0, 0, 3600000) > 0;
            }
            else{
                c.mode_prompt_enabled = Boolean(p, "mode_prompt_enabled", c.mode_prompt_enabled);
            }
            Integer(p, "obstacle_limit_ms", 0, 0, 3600000);

            c.low_battery_trigger = Number(p, "low_battery_trigger_percent", c.low_battery_trigger, 0, 100);
            c.low_battery_recover = Number(p, "low_battery_recover_percent", c.low_battery_recover, 0, 100);
            Require(c.low_battery_recover > c.low_battery_trigger, "Battery recovery must exceed trigger");

            c.linear_enter = Number(p, "linear_enter_m_s", c.linear_enter, 0.000001, 100);
            c.linear_exit = Number(p, "linear_exit_m_s", c.linear_exit, 0, c.linear_enter);
            c.angular_enter = Number(p, "angular_enter_rad_s", c.angular_enter, 0.000001, 100);
            c.angular_exit = Number(p, "angular_exit_rad_s", c.angular_exit, 0, c.angular_enter);
            Require(c.linear_exit < c.linear_enter && c.angular_exit < c.angular_enter,
                    "Motion hysteresis requires exit < enter");

            const auto slash = path.find_last_of('/');
            const std::string base = slash == std::string::npos ? "." : path.substr(0, slash);
            // 未指定录音目录时，沿用配置文件所在目录。
            std::string resource_base = String(audio, "resource_dir");

            if (resource_base.empty()){
                resource_base = base;
            }
            else if (resource_base.front() != '/'){
                resource_base = base + "/" + resource_base;
            }
            if (resource_base.empty() || resource_base.back() != '/'){
                resource_base += '/';
            }

            for (const auto& key : doc["voices"].getMemberNames()){
                const auto& entry = doc["voices"][key];
                Require(entry.isObject(), "Voice entry must be an object: " + key);
                VoiceResource resource; // 播放所需的资源：录音文件路径，以及用于文本合成的文案
                resource.file_path = String(entry, "file");
                resource.fallback_text = Trim(String(entry, "text"));
                if (!resource.file_path.empty() && resource.file_path.front() != '/'){
                    resource.file_path = resource_base + resource.file_path;
                }
                c.voices.emplace(key, std::move(resource));
            }
            out = std::move(c);
            return true;
        }
        catch (const std::exception& e){
            error = e.what();
            return false;
        }
    }
} // namespace audioplay_detail
