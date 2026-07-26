#pragma once
#include <functional>
#include <unordered_map>
#include <typeindex>
#include <vector>
#include <memory>
#include <mutex>
#include <exception>
#include <iostream>

class EventBus {
public:
    template<typename EventType>
    using Listener = std::function<void(const EventType&)>;

    // Bir dinleyicinin patlamasi tum surecin cokmesine yol acmamali:
    // publish() asla exception sizdirmaz.
    template<typename EventType>
    void publish(const EventType& event) noexcept {
        std::vector<std::shared_ptr<void>> listenersCopy;

        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = listeners_.find(std::type_index(typeid(EventType)));
            if (it != listeners_.end()) {
                listenersCopy = it->second; // copy the vector
            }
        }

        // Notify listeners outside lock
        for (auto& fn : listenersCopy) {
            if (!fn) {
                continue;
            }
            auto listener = static_cast<Listener<EventType>*>(fn.get());
            if (listener == nullptr || !(*listener)) {
                continue; // bos std::function -> cagirmak bad_function_call atardi
            }
            try {
                (*listener)(event);
            } catch (const std::exception& e) {
                std::cerr << "EventBus: listener for " << typeid(EventType).name()
                          << " threw an exception: " << e.what() << " (event dropped)\n";
            } catch (...) {
                std::cerr << "EventBus: listener for " << typeid(EventType).name()
                          << " threw an unknown exception (event dropped)\n";
            }
        }
    }

    template<typename EventType>
    void subscribe(Listener<EventType> listener) {
        if (!listener) {
            std::cerr << "EventBus: refusing to subscribe an empty listener for "
                      << typeid(EventType).name() << "\n";
            return;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        auto key = std::type_index(typeid(EventType));
        auto wrapper = std::make_shared<Listener<EventType>>(std::move(listener));
        listeners_[key].push_back(wrapper);
    }

private:
    std::unordered_map<std::type_index, std::vector<std::shared_ptr<void>>> listeners_;
    std::mutex mutex_;
};
