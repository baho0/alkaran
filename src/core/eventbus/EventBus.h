#pragma once
#include <functional>
#include <unordered_map>
#include <typeindex>
#include <vector>
#include <memory>
#include <mutex>

class EventBus {
public:
    template<typename EventType>
    using Listener = std::function<void(const EventType&)>;

    template<typename EventType>
    void publish(const EventType& event) {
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
            auto listener = static_cast<Listener<EventType>*>(fn.get());
            (*listener)(event);
        }
    }

    template<typename EventType>
    void subscribe(Listener<EventType> listener) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto key = std::type_index(typeid(EventType));
        auto wrapper = std::make_shared<Listener<EventType>>(std::move(listener));
        listeners_[key].push_back(wrapper);
    }

private:
    std::unordered_map<std::type_index, std::vector<std::shared_ptr<void>>> listeners_;
    std::mutex mutex_;
};
