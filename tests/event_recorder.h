#pragma once

#include "modules/event_tools.h"
#include "modules/module.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace tracker::tests {

struct SentEvent {
    std::uint32_t port = 0;
    modules::Event event;
    /// Only for changes of controllers.
    std::uint8_t controller = 0;
    std::int32_t automation = -1;

    bool operator==(const SentEvent&) const = default;
};

/// Remembers what a module sends.
class EventRecorder final : public modules::EventOutput {
public:
    explicit EventRecorder(std::vector<std::uint32_t> ports = {0}) : ports_(std::move(ports)) {}

    [[nodiscard]] std::size_t port_count() const noexcept override { return ports_.size(); }
    [[nodiscard]] std::uint32_t port(std::size_t index) const noexcept override {
        return ports_[index];
    }
    void send(std::uint32_t port, const modules::Event& event) noexcept override {
        sent.push_back({port, event, 0, -1});
    }
    void automate(std::uint32_t port, std::uint8_t controller, std::int32_t value,
                  std::uint32_t offset) noexcept override {
        sent.push_back(
            {port, {.type = modules::EventType::controller, .offset = offset}, controller, value});
    }
    /// As for a controller from 0 to automation_max.
    void set_hertz(std::uint32_t port, std::uint8_t controller, std::int32_t hertz,
                   std::int32_t lowest, std::int32_t highest,
                   std::uint32_t offset) noexcept override {
        automate(port, controller, modules::between(lowest, highest, hertz), offset);
    }

    std::vector<SentEvent> sent;

private:
    std::vector<std::uint32_t> ports_;
};

} // namespace tracker::tests
