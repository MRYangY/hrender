#include <hrender/Engine.hpp>
#include <hrender/assets/GaussianFixture.hpp>
#include <hrender/assets/GaussianPly.hpp>
#include <hrender/core/Version.hpp>
#include <hrender/platform/Browser.hpp>
#include <hrender/renderer/gaussian/ShaderAbi.hpp>

#include <emscripten.h>
#include <emscripten/val.h>
#include <algorithm>
#include <cmath>
#include <limits>

using namespace hrender;
using emscripten::val;

namespace {
std::unique_ptr<Engine> engine;
SceneSnapshot scene;
Camera camera;
gaussian::ReferenceSettings settings;
std::string reply;
std::vector<Error> errors;
std::vector<float> referencePixels;

const char* errorName(ErrorCode code) {
    switch (code) {
    case ErrorCode::Unsupported: return "Unsupported";
    case ErrorCode::BackendUnavailable: return "BackendUnavailable";
    case ErrorCode::InvalidArgument: return "InvalidArgument";
    case ErrorCode::InvalidState: return "InvalidState";
    case ErrorCode::Validation: return "Validation";
    case ErrorCode::CapacityExceeded: return "CapacityExceeded";
    case ErrorCode::DeviceLost: return "DeviceLost";
    case ErrorCode::BackendError: return "BackendError";
    case ErrorCode::Busy: return "Busy";
    case ErrorCode::Cancelled: return "Cancelled";
    }
    return "BackendError";
}

val errorValue(const Error& error) {
    auto out = val::object();
    out.set("code", std::string(errorName(error.code)));
    out.set("message", error.message);
    return out;
}

const char* result(const val& value, bool ok) {
    auto envelope = val::object();
    envelope.set("ok", ok);
    envelope.set(ok ? "value" : "error", value);
    reply = val::global("JSON").call<std::string>("stringify", envelope);
    return reply.c_str();
}
const char* success(const val& value = val::null()) { return result(value, true); }
const char* failure(const Error& error) { return result(errorValue(error), false); }
const char* unavailable() { return failure({ErrorCode::InvalidState, "Engine is not initialized"}); }
const char* finish(const Result<void>& value) { return value ? success() : failure(value.error()); }

template<class T> val optionalNumber(const std::optional<T>& x) { return x ? val(double(*x)) : val::null(); }
val extentValue(Extent2D extent) { auto out=val::object(); out.set("width", extent.width); out.set("height", extent.height); return out; }
val triple(math::Vec3 v) { auto out=val::array(); out.set(0,v.x); out.set(1,v.y); out.set(2,v.z); return out; }
val cameraValue(const Camera& value) {
    auto out=val::object(); auto q=val::array();
    q.set(0,value.orientation.w); q.set(1,value.orientation.x); q.set(2,value.orientation.y); q.set(3,value.orientation.z);
    out.set("position",triple(value.position)); out.set("orientation",q);
    out.set("verticalFovRadians",value.verticalFovRadians); out.set("nearPlane",value.nearPlane); out.set("farPlane",value.farPlane); return out;
}

val statsValue(const FrameStatistics& s) {
    auto o=val::object();
    o.set("frameId",double(s.frameId)); o.set("resourceGeneration",double(s.resourceGeneration));
    o.set("sceneRevision",double(s.sceneRevision)); o.set("cameraRevision",double(s.cameraRevision));
    o.set("backend",std::string("WebGPU")); o.set("profile",s.profile); o.set("extent",extentValue(s.extent));
    o.set("inputGaussians",s.inputGaussians); o.set("tileCount",s.tileCount); o.set("referenceCapacity",s.referenceCapacity); o.set("radixPasses",s.radixPasses);
    o.set("sceneAssetBytes",double(s.sceneAssetBytes)); o.set("allocatedBufferBytes",double(s.allocatedBufferBytes));
    o.set("allocatedTextureBytes",double(s.allocatedTextureBytes)); o.set("referenceBufferBytes",double(s.referenceBufferBytes));
    o.set("visibleGaussians",optionalNumber(s.visibleGaussians)); o.set("referenceCount",optionalNumber(s.referenceCount));
    o.set("gpuStatusFlags",optionalNumber(s.gpuStatusFlags)); o.set("logicalReferenceBytes",optionalNumber(s.logicalReferenceBytes));
    auto stages=val::object(); stages.set("resetMs",s.stages.preprocess.resetMs); stages.set("projectionMs",s.stages.preprocess.projectionMs);
    stages.set("countMs",s.stages.preprocess.countMs); stages.set("scanMs",s.stages.preprocess.scanMs); stages.set("emitMs",s.stages.preprocess.emitMs);
    stages.set("sortMs",s.stages.sortMs); stages.set("rangeMs",s.stages.rangeMs); stages.set("rasterMs",s.stages.rasterMs); stages.set("displayMs",s.stages.displayMs); o.set("stages",stages);
    o.set("prepareWallMs",s.prepareWallMs); o.set("encodingMs",s.encodingMs); o.set("presentationEncodingMs",s.presentationEncodingMs);
    o.set("diagnosticsEncodingMs",s.diagnosticsEncodingMs); o.set("submitCpuMs",s.submitCpuMs);
    o.set("submitToCompletionMs",optionalNumber(s.submitToCompletionMs)); o.set("gpuTimeMs",optionalNumber(s.gpuTimeMs));
    o.set("complete",s.complete); o.set("error",s.error ? errorValue(*s.error) : val::null()); return o;
}

val captureValue(const DebugCaptureResult& capture) {
    auto o=val::object(); o.set("requestId",double(capture.requestId)); o.set("frameId",double(capture.frameId));
    o.set("pass",std::string(debugPassName(capture.pass))); o.set("totalRecords",capture.totalRecords); o.set("recordCount",capture.recordCount);
    o.set("truncated",capture.truncated); o.set("error",capture.error ? errorValue(*capture.error) : val::null());
    o.set("statistics",capture.statistics ? statsValue(*capture.statistics) : val::null());
    auto fields=val::array();
    for (size_t i=0; i<capture.fields.size(); ++i) {
        const auto& field=capture.fields[i]; auto f=val::object(); auto values=val::array();
        f.set("field",std::string(debugFieldName(field.field)));
        f.set("type",std::string(std::holds_alternative<std::vector<float>>(field.values) ? "f32" : "u32"));
        std::visit([&](const auto& list){ for(size_t j=0;j<list.size();++j) values.set(static_cast<unsigned>(j), double(list[j])); },field.values);
        f.set("values",values); fields.set(static_cast<unsigned>(i),f);
    }
    o.set("fields",fields); return o;
}

const char* captureId(Result<uint64_t> id) { return id ? success(val(double(id.value()))) : failure(id.error()); }
bool validId(double id) { return std::isfinite(id) && id>=1 && id<=9007199254740991.0 && std::floor(id)==id; }
}

extern "C" {
EMSCRIPTEN_KEEPALIVE const char* hr_version() {
    const auto v=version(); auto o=val::object();
    o.set("version",std::to_string(v.major)+"."+std::to_string(v.minor)+"."+std::to_string(v.patch)); o.set("shaderAbi",gaussian::abi::version); return success(o);
}
EMSCRIPTEN_KEEPALIVE const char* hr_create(int backend, const char* selector, uint32_t width, uint32_t height,
    uint32_t tileSize,uint32_t maxReferences,uint32_t maxPixels,float sigma,float minVariance,float alphaThreshold,float alphaCap,float cutoff,
    float r,float g,float b,uint32_t maxFrames,uint32_t maxPending,uint32_t maxRecords,uint32_t maxBytes,uint32_t history) {
    if(engine) return failure({ErrorCode::InvalidState,"Engine already initialized"});
    if(backend<0 || backend>3 || !selector) return failure({ErrorCode::InvalidArgument,"Invalid backend or canvas"});
    auto device=rhi::createDevice(static_cast<rhi::Backend>(backend)); if(!device) return failure(device.error());
    auto surface=platform::createCanvasSurface(*device.value(),{selector,{width,height}}); if(!surface) return failure(surface.error());
    EngineOptions options; options.settings.extent={width,height}; options.settings.tileSize=tileSize; options.settings.maxReferences=maxReferences;
    options.settings.maxPixels=maxPixels; options.settings.sigmaCutoff=sigma; options.settings.minVariance=minVariance; options.settings.alphaThreshold=alphaThreshold;
    options.settings.alphaCap=alphaCap; options.settings.transmittanceCutoff=cutoff; options.settings.background={r,g,b};
    options.maxFramesInFlight=maxFrames; options.maxPendingCaptures=maxPending; options.maxCaptureRecords=maxRecords; options.maxCaptureBytes=maxBytes; options.maxFrameHistory=history;
    options.onError=[](const Error& error){ if(errors.size()==64) errors.erase(errors.begin()); errors.push_back(error); };
    const auto configured=options.settings;
    auto created=Engine::create(std::move(device).value(),std::move(surface).value(),std::move(options)); if(!created) return failure(created.error());
    engine=std::move(created).value(); settings=configured; scene={}; camera={}; errors.clear(); return success();
}
EMSCRIPTEN_KEEPALIVE const char* hr_capabilities() {
    if(!engine) return unavailable(); const auto& c=engine->capabilities(); auto o=val::object();
    o.set("backend",std::string("WebGPU")); o.set("profile",std::string("Gaussian GPU Compute")); o.set("adapterDescription",c.adapterDescription);
    o.set("maxBufferSize",double(c.maxBufferSize)); o.set("maxStorageBufferBindingSize",double(c.maxStorageBufferBindingSize));
    o.set("maxTextureDimension2D",c.maxTextureDimension2D); o.set("maxStorageBuffersPerShaderStage",c.maxStorageBuffersPerShaderStage);
    o.set("maxComputeInvocationsPerWorkgroup",c.maxComputeInvocationsPerWorkgroup); o.set("maxComputeWorkgroupsPerDimension",c.maxComputeWorkgroupsPerDimension);
    o.set("maxStorageTexturesPerShaderStage",c.maxStorageTexturesPerShaderStage); o.set("gpuTimestamps",false); return success(o);
}
EMSCRIPTEN_KEEPALIVE const char* hr_scene(const float* packed,uint32_t count) {
    if(!engine) return unavailable(); if(count && !packed) return failure({ErrorCode::InvalidArgument,"Missing Gaussian records"});
    if(uint64_t(count)*sizeof(gaussian::abi::GpuGaussian)>engine->capabilities().maxStorageBufferBindingSize || uint64_t(count)*14*4>SIZE_MAX)
        return failure({ErrorCode::CapacityExceeded,"Gaussian input exceeds device or addressable limit"});
    std::vector<Gaussian> gaussians; gaussians.reserve(count);
    for(uint32_t i=0;i<count;++i) { const auto* v=packed+size_t(i)*14; gaussians.push_back({{v[0],v[1],v[2]},{v[3],v[4],v[5]},math::Quat(v[6],v[7],v[8],v[9]),{v[10],v[11],v[12]},v[13]}); }
    Scene source; auto asset=source.addGaussianAsset(std::move(gaussians)); if(!asset) return failure(asset.error());
    auto instance=source.addGaussianInstance({asset.value(),{}}); if(!instance) return failure(instance.error());
    auto snapshot=source.snapshot(); if(!snapshot) return failure(snapshot.error());
    auto status=engine->setScene(snapshot.value()); if(!status) return failure(status.error()); scene=std::move(snapshot).value(); return success();
}
EMSCRIPTEN_KEEPALIVE const char* hr_ply(const std::byte* bytes, uint32_t length) {
    if (!engine) return unavailable();
    if (!bytes || !length) return failure({ErrorCode::InvalidArgument, "Empty Gaussian PLY"});
    const auto& caps = engine->capabilities();
    const auto storage = std::min(caps.maxStorageBufferBindingSize, caps.maxBufferSize);
    const auto limit = std::min<uint64_t>(storage / sizeof(gaussian::abi::GpuProjectedGaussian), 1'000'000);
    auto asset = assets::loadGaussianPly({bytes, length}, static_cast<uint32_t>(limit), storage);
    if (!asset) return failure(asset.error());
    auto& value = asset.value();
    auto metadata = val::object();
    metadata.set("gaussianCount", double(value.scene.gaussians.size()));
    const auto stride = value.scene.shStride;
    metadata.set("shDegree", uint32_t(std::sqrt(stride / 3)) - 1);
    metadata.set("minimum", triple(value.minimum));
    metadata.set("maximum", triple(value.maximum));
    auto status = engine->setScene(std::move(value.scene));
    if (!status) return failure(status.error());
    scene = {};
    scene.shStride = stride;
    return success(metadata);
}
EMSCRIPTEN_KEEPALIVE const char* hr_fixture() {
    if(!engine) return unavailable(); auto fixture=assets::makeGaussianFixture(); if(!fixture) return failure(fixture.error());
    auto snapshot=fixture.value().scene.snapshot(); if(!snapshot) return failure(snapshot.error());
    auto status=engine->setScene(snapshot.value()); if(!status) return failure(status.error()); scene=std::move(snapshot).value();
    status=engine->setCamera(fixture.value().camera); if(!status) return failure(status.error()); camera=fixture.value().camera;
    auto o=val::object(); o.set("gaussianCount",double(scene.gaussians.size())); o.set("camera",cameraValue(camera)); o.set("recommendedExtent",extentValue(fixture.value().extent)); o.set("background",triple(fixture.value().background)); return success(o);
}
EMSCRIPTEN_KEEPALIVE const char* hr_camera(const float* v) {
    if(!engine) return unavailable(); if(!v) return failure({ErrorCode::InvalidArgument,"Missing camera"});
    Camera next{{v[0],v[1],v[2]},math::Quat(v[3],v[4],v[5],v[6]),v[7],v[8],v[9]};
    auto status=engine->setCamera(next); if(!status) return failure(status.error()); camera=next; return success();
}
EMSCRIPTEN_KEEPALIVE const char* hr_prepare() { return engine ? finish(engine->prepare()) : unavailable(); }
EMSCRIPTEN_KEEPALIVE const char* hr_render() { return engine ? captureId(engine->renderFrame()) : unavailable(); }
EMSCRIPTEN_KEEPALIVE const char* hr_resize(uint32_t width,uint32_t height) {
    if(!engine) return unavailable(); auto status=engine->resize({width,height}); settings.extent=engine->extent(); return finish(status);
}
EMSCRIPTEN_KEEPALIVE const char* hr_poll() { return engine ? finish(engine->poll()) : unavailable(); }
EMSCRIPTEN_KEEPALIVE const char* hr_statistics(double id) {
    if(!engine) return unavailable(); if(id!=0 && !validId(id)) return failure({ErrorCode::InvalidArgument,"Invalid frame ID"});
    auto stats=id==0?engine->latestFrameStatistics():engine->frameStatistics(static_cast<uint64_t>(id)); return success(stats?statsValue(*stats):val::null());
}
EMSCRIPTEN_KEEPALIVE const char* hr_request(uint32_t pass,const uint32_t* fields,uint32_t count,uint32_t maxRecords) {
    if(!engine) return unavailable(); if(pass>static_cast<uint32_t>(DebugPass::Raster) || count>23 || (count&&!fields)) return failure({ErrorCode::InvalidArgument,"Invalid capture selector"});
    DebugCaptureRequest request{static_cast<DebugPass>(pass),{},maxRecords};
    for(uint32_t i=0;i<count;++i){ if(fields[i]>static_cast<uint32_t>(DebugField::Transmittance)) return failure({ErrorCode::InvalidArgument,"Invalid capture field"}); request.fields.push_back(static_cast<DebugField>(fields[i])); }
    return captureId(engine->requestDebugCapture(std::move(request)));
}
EMSCRIPTEN_KEEPALIVE const char* hr_take(double id) {
    if(!engine) return unavailable(); if(!validId(id)) return failure({ErrorCode::InvalidArgument,"Invalid request ID"});
    auto value=engine->takeDebugCapture(static_cast<uint64_t>(id)); if(!value) return failure(value.error()); return success(value.value()?captureValue(*value.value()):val::null());
}
EMSCRIPTEN_KEEPALIVE const char* hr_cancel(double id) { if(!engine) return unavailable(); if(!validId(id)) return failure({ErrorCode::InvalidArgument,"Invalid request ID"}); return finish(engine->cancelDebugCapture(static_cast<uint64_t>(id))); }
EMSCRIPTEN_KEEPALIVE const char* hr_errors() { auto o=val::array(); for(size_t i=0;i<errors.size();++i) o.set(static_cast<unsigned>(i),errorValue(errors[i])); errors.clear(); return success(o); }
EMSCRIPTEN_KEEPALIVE const char* hr_reference() {
    if(!engine) return unavailable(); auto frame=gaussian::renderReference(scene,camera,settings); if(!frame) return failure(frame.error());
    const auto& image=frame.value().image; referencePixels.clear(); referencePixels.reserve(image.pixels.size()*4);
    for(const auto& p:image.pixels){ referencePixels.push_back(p.linearColor.x); referencePixels.push_back(p.linearColor.y); referencePixels.push_back(p.linearColor.z); referencePixels.push_back(p.transmittance); }
    auto o=val::object(); o.set("extent",extentValue(image.extent)); o.set("visibleGaussians",double(std::ranges::count_if(frame.value().projected,[](const auto& p){return p.visible;})));
    o.set("referenceCount",double(frame.value().sorted.size())); o.set("address",double(reinterpret_cast<uintptr_t>(referencePixels.data()))); o.set("length",double(referencePixels.size())); return success(o);
}
EMSCRIPTEN_KEEPALIVE void hr_clear_reference() { std::vector<float>().swap(referencePixels); }
EMSCRIPTEN_KEEPALIVE const char* hr_dispose() { if(!engine) return success(); auto status=engine->dispose(); engine.reset(); scene={}; hr_clear_reference(); return finish(status); }
}
