#pragma once

#ifndef polymer_uniform_override_hpp
#define polymer_uniform_override_hpp

#include "polymer-core/math/math-core.hpp"
#include "polymer-core/tools/property.hpp"
#include "polymer-gfx-gl/gl-api.hpp"

#include "nonstd/variant.hpp"

#include <string>
#include <unordered_map>

namespace polymer
{
    typedef nonstd::variant<
        polymer::property<bool>,
        polymer::property<int>,
        polymer::property<float>,
        polymer::property<float2>,
        polymer::property<float3>,
        polymer::property<float4>,
        polymer::property<std::string>> uniform_variant_t;

    // Sets the int, float and float2/3/4 entries of a table on the program; bool and string entries are skipped.
    inline void apply_uniform_table(gl_shader & program, const std::unordered_map<std::string, uniform_variant_t> & table)
    {
        for (const std::pair<const std::string, uniform_variant_t> & uniform : table)
        {
            if (const polymer::property<int> * val = nonstd::get_if<polymer::property<int>>(&uniform.second))       program.uniform(uniform.first, *val);
            if (const polymer::property<float> * val = nonstd::get_if<polymer::property<float>>(&uniform.second))   program.uniform(uniform.first, *val);
            if (const polymer::property<float2> * val = nonstd::get_if<polymer::property<float2>>(&uniform.second)) program.uniform(uniform.first, *val);
            if (const polymer::property<float3> * val = nonstd::get_if<polymer::property<float3>>(&uniform.second)) program.uniform(uniform.first, *val);
            if (const polymer::property<float4> * val = nonstd::get_if<polymer::property<float4>>(&uniform.second)) program.uniform(uniform.first, *val);
        }
    }

    struct uniform_override_t
    {
        std::unordered_map<std::string, polymer::uniform_variant_t> table;
    };
}

#endif // end polymer_uniform_override_hpp
