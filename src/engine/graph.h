#pragma once

#include "core/project.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace tracker::engine {

/// An order in which modules can be rendered, so that each comes after its inputs. Holds only the
/// modules that reach the output, which is last. Empty if there is no output module.
class RenderPlan {
public:
    static constexpr std::uint32_t no_node = 0xFFFFFFFF;

    struct Node {
        std::uint32_t slot = 0; ///< Module slot in the project.
        std::size_t first_input = 0;
        std::size_t input_count = 0;
        std::size_t first_output = 0;
        std::size_t output_count = 0;
        std::size_t first_note_port = 0;
        std::size_t note_port_count = 0;
        bool delayed = false; ///< Its sound only goes to nodes whose `delayed_input` it is.
        /// The node whose sound of a while ago takes the place of all inputs, if `gets_delayed`. It
        /// can come later in the order.
        std::uint32_t delayed_input = no_node;
        bool gets_delayed = false; ///< With `no_node`, it gets silence.
    };

    struct Output {
        static constexpr std::uint32_t not_rendered = no_node;

        std::uint32_t port = 0;
        std::uint32_t node = not_rendered; ///< The receiver, if it reaches the output.
        /// The SunVox number of the controller that the link leads to, or 0 for the whole module.
        std::uint8_t controller = 0;
    };

    [[nodiscard]] static RenderPlan compile(const core::Project& project);

    [[nodiscard]] std::span<const Node> nodes() const noexcept { return nodes_; }
    /// Node numbers of the inputs, in the module's own order. Without links that delay the sound,
    /// and those that lead to a controller.
    [[nodiscard]] std::span<const std::uint32_t> inputs(const Node& node) const noexcept {
        return std::span(inputs_).subspan(node.first_input, node.input_count);
    }
    /// Where a node leads, sorted by port. No two have the same one.
    [[nodiscard]] std::span<const Output> outputs(std::size_t node) const noexcept {
        return std::span(outputs_).subspan(nodes_[node].first_output, nodes_[node].output_count);
    }
    /// The ports of all links from a node that notes can take, in rising order.
    [[nodiscard]] std::span<const std::uint32_t> note_ports(std::size_t node) const noexcept {
        return std::span(note_ports_)
            .subspan(nodes_[node].first_note_port, nodes_[node].note_port_count);
    }
    /// Where each of the inputs() is among the module's links.
    [[nodiscard]] std::span<const std::uint32_t> input_links(const Node& node) const noexcept {
        return std::span(input_links_).subspan(node.first_input, node.input_count);
    }
    /// Links left out because they would close a cycle.
    [[nodiscard]] std::size_t dropped_links() const noexcept { return dropped_links_; }

private:
    std::vector<Node> nodes_;
    std::vector<std::uint32_t> inputs_;
    std::vector<std::uint32_t> input_links_;
    std::vector<Output> outputs_;
    std::vector<std::uint32_t> note_ports_;
    std::size_t dropped_links_ = 0;
};

} // namespace tracker::engine
