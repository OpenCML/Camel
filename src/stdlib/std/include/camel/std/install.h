// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

// The standard library's installation entries. They live here, not in the kernel's install header:
// the entry that installs std names std, and the kernel does not name std. A host that installs
// only the kernel never includes this.

extern "C" {

/// Installs std: the kernel first (it depends on it), then the standard library's contributed
/// registrations. Called by camel::boot().
void camel_install_std();

} // extern "C"
