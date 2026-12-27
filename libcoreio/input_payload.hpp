#pragma once

#include "condrv_io.hpp"

#include "win32/handle.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <span>
#include <vector>

namespace corehost::coreio
{

// Reads the full variable-length input payload of an io_msg. ConDrv may place
// payload bytes beyond the local io_msg body; those bytes are fetched with
// IOCTL_READ_INPUT into the request-owned io_msg.input_payload. Pending
// requests therefore keep their input with the copied message.
class input_payload_reader
{
  public:
    explicit input_payload_reader(win32::handle_view server) noexcept : server_{server}
    {
    }

    [[nodiscard]] std::span<const std::byte> read(io_msg &message, std::size_t offset)
    {
        const auto total = static_cast<std::size_t>(message.descriptor.InputSize);
        if (offset >= total || offset >= sizeof(message.body))
        {
            return {};
        }

        const auto local = std::min(total - offset, sizeof(message.body) - offset);
        if (local == total - offset)
        {
            return std::span<const std::byte>{reinterpret_cast<const std::byte *>(message.body) + offset, local};
        }

        const auto tail = total - offset;
        if (message.input_payload.size() != tail || message.input_payload_offset != offset)
        {
            // The prefix is already complete in the local io_msg body; the tail
            // is filled by IOCTL_READ_INPUT. Keep resize+memcpy here: this is
            // partial initialization, not copying a complete range into a vector.
            message.input_payload.resize(tail);
            std::memcpy(message.input_payload.data(), message.body + offset, local);
            read_input(server_, message.descriptor.Identifier, static_cast<ULONG>(offset + local),
                       std::span<BYTE>{message.input_payload.data() + local, tail - local});
            message.input_payload_offset = static_cast<ULONG>(offset);
        }
        return std::span<const std::byte>{reinterpret_cast<const std::byte *>(message.input_payload.data()), tail};
    }

  private:
    win32::handle_view server_;
};

} // namespace corehost::coreio
