#pragma once

#ifndef procedural_sky_h
#define procedural_sky_h

#include "polymer-core/math/math-core.hpp"
#include "polymer-core/util/util.hpp"

#include "polymer-gfx-gl/gl-api.hpp"
#include "polymer-gfx-gl/gl-procedural-mesh.hpp"
#include "polymer-gfx-gl/gl-loaders.hpp"

#include "polymer-engine/asset/asset-handle-utils.hpp"

#include "nlohmann/json.hpp"
using json = nlohmann::json;

#if defined(POLYMER_PLATFORM_WINDOWS)
#pragma warning(push)
#pragma warning(disable : 4244)
#pragma warning(disable : 4305)
#endif

namespace
{
    #include "hosek_data_rgb.inl"
}

namespace detail
{
    using namespace polymer;

    inline double evaluate_spline(const double * spline, size_t stride, double value)
    {
        return
        1 *  pow(1 - value, 5) *                 spline[0 * stride] +
        5 *  pow(1 - value, 4) * pow(value, 1) * spline[1 * stride] +
        10 * pow(1 - value, 3) * pow(value, 2) * spline[2 * stride] +
        10 * pow(1 - value, 2) * pow(value, 3) * spline[3 * stride] +
        5 *  pow(1 - value, 1) * pow(value, 4) * spline[4 * stride] +
        1 *                      pow(value, 5) * spline[5 * stride];
    }
    
    inline double evaluate(const double * dataset, size_t stride, float turbidity, float albedo, float sunTheta)
    {
        // splines are functions of elevation^1/3
        double elevationK = pow(std::max<float>(0.f, 1.f - sunTheta / (POLYMER_PI / 2.f)), 1.f / 3.0f);
        
        // table has values for turbidity 1..10
        int turbidity0 = polymer::clamp<int>(static_cast<int>(turbidity), 1, 10);
        int turbidity1 = std::min(turbidity0 + 1, 10);
        float turbidityK = polymer::clamp(turbidity - turbidity0, 0.f, 1.f);
        
        const double * datasetA0 = dataset;
        const double * datasetA1 = dataset + stride * 6 * 10;
        
        double a0t0 = evaluate_spline(datasetA0 + stride * 6 * (turbidity0 - 1), stride, elevationK);
        double a1t0 = evaluate_spline(datasetA1 + stride * 6 * (turbidity0 - 1), stride, elevationK);
        double a0t1 = evaluate_spline(datasetA0 + stride * 6 * (turbidity1 - 1), stride, elevationK);
        double a1t1 = evaluate_spline(datasetA1 + stride * 6 * (turbidity1 - 1), stride, elevationK);
        
        return a0t0 * (1 - albedo) * (1 - turbidityK) + a1t0 * albedo * (1 - turbidityK) + a0t1 * (1 - albedo) * turbidityK + a1t1 * albedo * turbidityK;
    }
    
    inline polymer::float3 hosek_wilkie(float cos_theta, float gamma, float cos_gamma, polymer::float3 A, polymer::float3 B, polymer::float3 C, polymer::float3 D, polymer::float3 E, polymer::float3 F, polymer::float3 G, polymer::float3 H, polymer::float3 I)
    {
        polymer::float3 chi = (1.f + cos_gamma * cos_gamma) / pow(1.f + H * H - 2.f * cos_gamma * H, polymer::float3(1.5f));
        return (1.f + A * exp(B / (cos_theta + 0.01f))) * (C + D * exp(E * gamma) + F * (cos_gamma * cos_gamma) + G * chi + I * (float) sqrt(std::max(0.f, cos_theta)));
    }

    // An Analytic Model for Full Spectral Sky-Dome Radiance (Lukas Hosek, Alexander Wilkie)
    struct HosekSkyRadianceData
    {
        float3 A, B, C, D, E, F, G, H, I;
        float3 Z;
        static HosekSkyRadianceData compute(float3 sun_direction, float turbidity, float albedo, float normalizedSunY);
    };

    inline HosekSkyRadianceData HosekSkyRadianceData::compute(float3 sun_direction, float turbidity, float albedo, float normalizedSunY)
    {
        float3 A, B, C, D, E, F, G, H, I;
        float3 Z;
    
        const float sunTheta = std::acos(clamp(sun_direction.y, 0.f, 1.f));

        for (int i = 0; i < 3; ++i)
        {
            A[i] = evaluate(::datasetsRGB[i] + 0, 9, turbidity, albedo, sunTheta);
            B[i] = evaluate(::datasetsRGB[i] + 1, 9, turbidity, albedo, sunTheta);
            C[i] = evaluate(::datasetsRGB[i] + 2, 9, turbidity, albedo, sunTheta);
            D[i] = evaluate(::datasetsRGB[i] + 3, 9, turbidity, albedo, sunTheta);
            E[i] = evaluate(::datasetsRGB[i] + 4, 9, turbidity, albedo, sunTheta);
            F[i] = evaluate(::datasetsRGB[i] + 5, 9, turbidity, albedo, sunTheta);
            G[i] = evaluate(::datasetsRGB[i] + 6, 9, turbidity, albedo, sunTheta);
        
            // Swapped in the dataset
            H[i] = evaluate(::datasetsRGB[i] + 8, 9, turbidity, albedo, sunTheta);
            I[i] = evaluate(::datasetsRGB[i] + 7, 9, turbidity, albedo, sunTheta);
        
            Z[i] = evaluate(::datasetsRGBRad[i], 1, turbidity, albedo, sunTheta);
        }
    
        if (normalizedSunY)
        {
            float3 S = hosek_wilkie(std::cos(sunTheta), 0, 1.f, A, B, C, D, E, F, G, H, I) * Z;
            Z /= dot(S, float3(0.2126, 0.7152, 0.0722));
            Z *= normalizedSunY;
        }
    
        return {A, B, C, D, E, F, G, H, I, Z};
    }

} // end namespace detail

namespace polymer
{

    class gl_procedural_sky
    {

    protected:

        gl_mesh skyMesh;

    public:
    
        float2 sunPosition;
        float normalizedSunY = 1.15f;
        float albedo = 0.1f;
        float turbidity = 4.f;

        gl_procedural_sky()
        {
            skyMesh = make_sphere_mesh(1.0);
            set_sun_position(50, 110);
        }

        gl_procedural_sky & operator = (const gl_procedural_sky & other)
        {
            this->skyMesh = make_sphere_mesh(1.0);
            this->sunPosition = other.sunPosition;
            this->normalizedSunY = other.normalizedSunY;
            this->albedo = other.albedo;
            this->turbidity = other.turbidity;
            return *this;
        }

        gl_mesh & mesh() { return skyMesh; }
    
        // Set in degrees. Theta = 0 - 90, Phi = 0 - 360
        void set_sun_position(float theta, float phi)
        {
            sunPosition = {to_radians(theta), to_radians(phi)};
        }
    
        // Get in degrees
        float2 get_sun_position() const 
        { 
            return float2(to_degrees(sunPosition.x), to_degrees(sunPosition.y)); 
        }

        float3 get_sun_direction() const
        {
            // phi, theta
            return qrot(make_rotation_quat_axis_angle(float3(0,1,0), sunPosition.y), 
                   qrot(make_rotation_quat_axis_angle(float3(-1,0,0), sunPosition.x), float3(0,0,1)));
        }

        virtual void recompute(float turbidity, float albedo, float normalizedSunY) {};
    };

    class gl_hosek_sky : public gl_procedural_sky
    {
        ::detail::HosekSkyRadianceData data;
    
    public:
    
        gl_hosek_sky() { recompute(turbidity, albedo, normalizedSunY); }
        gl_hosek_sky(const gl_hosek_sky & other) { gl_procedural_sky::operator=(other); recompute(turbidity, albedo, normalizedSunY); }
        gl_hosek_sky & operator = (const gl_hosek_sky & other) { gl_procedural_sky::operator=(other); recompute(turbidity, albedo, normalizedSunY); return *this; }

        const ::detail::HosekSkyRadianceData & radiance_data() const { return data; }

        virtual void recompute(float turbidity, float albedo, float normalizedSunY) override
        {
            data = ::detail::HosekSkyRadianceData::compute(get_sun_direction(), turbidity, albedo, normalizedSunY);
        }
    };

    template<class F> void visit_fields(gl_procedural_sky & o, F f)
    {
        f("sun_position_theta_phi", o.sunPosition, range_metadata<float>{ 0.f, (float)POLYMER_PI });
        f("normalized_sun_y", o.normalizedSunY, range_metadata<float>{ 0.f, (float)POLYMER_PI });
        f("albedo", o.albedo, range_metadata<float>{ 0.01f, 4.f});
        f("turbidity", o.turbidity, range_metadata<float>{ 1.f, 14.f });
        o.recompute(o.turbidity, o.albedo, o.normalizedSunY);
    }

    inline void to_json(json & j, const gl_procedural_sky & p) {
        j = json::object();
        visit_fields(const_cast<gl_procedural_sky&>(p), [&j](const char * name, auto & field, auto... metadata)
        {
            j[name] = field;
        });
    }
    
    inline json normalize_sky_json_format(const json & archive)
    {
        if (archive.is_array())
        {
            json obj = json::object();
            for (const auto & pair : archive)
            {
                if (pair.is_array() && pair.size() == 2 && pair[0].is_string())
                {
                    obj[pair[0].get<std::string>()] = pair[1];
                }
            }
            return obj;
        }
        return archive;
    }

    inline void from_json(const json & archive, gl_procedural_sky & m) {
        const json obj = normalize_sky_json_format(archive);
        visit_fields(m, [&obj](const char * name, auto & field, auto... metadata) {
            field = obj.at(name).get<std::remove_reference_t<decltype(field)>>();
        });
    };

} // end namespace polymer

#pragma warning(pop)

#endif // end procedural_sky_h