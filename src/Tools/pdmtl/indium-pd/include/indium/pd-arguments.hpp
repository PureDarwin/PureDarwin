// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// indium-pd's side of MTLArgumentEncoder: the 8 bytes a resource is in an argument buffer, and the members of a
// shader's argument buffer struct
#pragma once

#include <indium/indium.hpp>

#include <memory>
#include <vector>

namespace IndiumPD {
	enum class ArgumentKind { buffer, texture, sampler, constant };

	// index: the member's [[id(n)]], offset and size in bytes (size is one element's), count 0 when it is no array
	struct ArgumentMember {
		ArgumentKind kind;
		size_t index, offset, size, count;
	};

	uint64_t argumentWord(std::shared_ptr<Indium::Buffer> buffer, size_t offset);
	uint64_t argumentWord(std::shared_ptr<Indium::Texture> texture);
	uint64_t argumentWord(std::shared_ptr<Indium::SamplerState> sampler);

	// what function has at a buffer index, empty when that is no struct
	std::vector<ArgumentMember> argumentMembers(std::shared_ptr<Indium::Function> function, size_t buffer, size_t &size, size_t &align);
};
