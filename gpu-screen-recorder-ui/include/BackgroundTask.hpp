#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace gsr {
    template <typename T>
    class BackgroundTask {
    public:
        void start(std::function<T()> task) {
            result = std::make_shared<Result>();
            std::thread([result = result, task = std::move(task)]() {
                T value = task();
                std::lock_guard<std::mutex> lock(result->mutex);
                result->value = std::move(value);
            }).detach();
        }

        std::optional<T> take_result() {
            if(!result)
                return std::nullopt;

            std::optional<T> value;
            {
                std::lock_guard<std::mutex> lock(result->mutex);
                value.swap(result->value);
            }

            if(value)
                result.reset();
            return value;
        }
    private:
        struct Result {
            std::mutex mutex;
            std::optional<T> value;
        };

        std::shared_ptr<Result> result;
    };
}
