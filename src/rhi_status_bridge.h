#pragma once

#include <string>
#include <string_view>

#include "error/status.h"
#include "rhi_types.h"

namespace rookie::rhi {

// Numeric compatibility between the C ABI status values and rookie_base capability-level codes.
static_assert(static_cast<int>(RHI_OK) == static_cast<int>(base::ErrorCode::kOk));
static_assert(static_cast<int>(RHI_ERR_INVALID_ARGUMENT) ==
              static_cast<int>(base::ErrorCode::kInvalidArgument));
static_assert(static_cast<int>(RHI_ERR_OUT_OF_RANGE) ==
              static_cast<int>(base::ErrorCode::kOutOfRange));
static_assert(static_cast<int>(RHI_ERR_NOT_FOUND) ==
              static_cast<int>(base::ErrorCode::kNotFound));
static_assert(static_cast<int>(RHI_ERR_ALREADY_EXISTS) ==
              static_cast<int>(base::ErrorCode::kAlreadyExists));
static_assert(static_cast<int>(RHI_ERR_IO_ERROR) ==
              static_cast<int>(base::ErrorCode::kIoError));
static_assert(static_cast<int>(RHI_ERR_UNSUPPORTED) ==
              static_cast<int>(base::ErrorCode::kNotSupported));
static_assert(static_cast<int>(RHI_ERR_NOT_IMPLEMENTED) ==
              static_cast<int>(base::ErrorCode::kNotImplemented));
static_assert(static_cast<int>(RHI_ERR_TIMEOUT) ==
              static_cast<int>(base::ErrorCode::kTimeout));
static_assert(static_cast<int>(RHI_ERR_CANCELLED) ==
              static_cast<int>(base::ErrorCode::kCancelled));
static_assert(static_cast<int>(RHI_ERR_INTERNAL) ==
              static_cast<int>(base::ErrorCode::kInternal));

rhi_status_t to_rhi_status(const base::Status& status);
base::Status make_status(rhi_status_t code, std::string message);

void set_last_error(const base::Status& status);
void set_last_error(rhi_status_t code, std::string message);
void clear_last_error();

[[nodiscard]] std::string_view domain_prefix(rhi_status_t code) noexcept;

}  // namespace rookie::rhi
