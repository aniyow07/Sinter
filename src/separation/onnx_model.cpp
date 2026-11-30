#include "separation/onnx_model.h"

#include <onnxruntime_cxx_api.h>

#include <stdexcept>

namespace sinter::separation {

namespace {

// One ONNX Runtime environment for the whole process (it owns the thread pools and logging).
Ort::Env& environment()
{
    static Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "sinter");
    return env;
}

Ort::SessionOptions baseOptions()
{
    Ort::SessionOptions options;
    options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
    // Required for BS-RoFormer on the GPU: with the memory pattern on, its memory use
    // balloons from the second chunk and each chunk takes ~60 s instead of ~2 s.
    options.DisableMemPattern();
    return options;
}

Ort::Session createSession(const std::filesystem::path& path, bool gpu)
{
    Ort::SessionOptions options = baseOptions();
    if (gpu) {
        Ort::CUDAProviderOptions cuda;
        // TF32 off: full fp32 matmuls, so GPU stems match the CPU reference (-77..-88 dB).
        cuda.Update({{"device_id", "0"}, {"use_tf32", "0"}});
        options.AppendExecutionProvider_CUDA_V2(*cuda);
    }
    return Ort::Session(environment(), path.c_str(), options);
}

std::vector<std::string> names(const Ort::Session& session, bool inputs)
{
    Ort::AllocatorWithDefaultOptions allocator;
    const size_t count = inputs ? session.GetInputCount() : session.GetOutputCount();
    std::vector<std::string> result;
    for (size_t i = 0; i < count; ++i) {
        auto name = inputs ? session.GetInputNameAllocated(i, allocator)
                           : session.GetOutputNameAllocated(i, allocator);
        result.emplace_back(name.get());
    }
    return result;
}

}  // namespace

struct OnnxModel::Impl {
    Ort::Session session{nullptr};
    Device device = Device::Cpu;
    std::string gpuError;
    std::vector<std::string> inputNames;
    std::vector<std::string> outputNames;
};

std::unique_ptr<OnnxModel> OnnxModel::open(const std::filesystem::path& path,
                                           DevicePreference preference, std::string& error)
{
    error.clear();
    if (!std::filesystem::exists(path)) {
        error = "model not found: " + path.string();
        return nullptr;
    }
    auto impl = std::make_unique<Impl>();
    if (preference == DevicePreference::Auto) {
        try {
            impl->session = createSession(path, true);
            impl->device = Device::Gpu;
        } catch (const Ort::Exception& e) {
            impl->gpuError = e.what();
        }
    }
    if (impl->device != Device::Gpu) {
        try {
            impl->session = createSession(path, false);
            impl->device = Device::Cpu;
        } catch (const Ort::Exception& e) {
            error = e.what();
            return nullptr;
        }
    }
    impl->inputNames = names(impl->session, true);
    impl->outputNames = names(impl->session, false);
    return std::unique_ptr<OnnxModel>(new OnnxModel(std::move(impl)));
}

OnnxModel::OnnxModel(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
OnnxModel::~OnnxModel() = default;

Device OnnxModel::device() const { return impl_->device; }
const std::string& OnnxModel::gpuError() const { return impl_->gpuError; }
const std::vector<std::string>& OnnxModel::inputNames() const { return impl_->inputNames; }
const std::vector<std::string>& OnnxModel::outputNames() const { return impl_->outputNames; }

std::vector<Tensor> OnnxModel::run(std::span<const TensorView> inputs)
{
    if (inputs.size() != impl_->inputNames.size())
        throw std::runtime_error("OnnxModel::run: expected " + std::to_string(impl_->inputNames.size()) +
                                 " inputs, got " + std::to_string(inputs.size()));

    const auto memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    std::vector<Ort::Value> values;
    std::vector<const char*> inputNames;
    for (size_t i = 0; i < inputs.size(); ++i) {
        const TensorView& in = inputs[i];
        // ORT takes a non-const pointer but does not write to inputs.
        values.push_back(Ort::Value::CreateTensor<float>(memory, const_cast<float*>(in.data.data()),
                                                         in.data.size(), in.shape.data(), in.shape.size()));
        inputNames.push_back(impl_->inputNames[i].c_str());
    }
    std::vector<const char*> outputNames;
    for (const auto& name : impl_->outputNames) outputNames.push_back(name.c_str());

    std::vector<Ort::Value> outputs;
    try {
        outputs = impl_->session.Run(Ort::RunOptions{nullptr}, inputNames.data(), values.data(), values.size(),
                                     outputNames.data(), outputNames.size());
    } catch (const Ort::Exception& e) {
        throw std::runtime_error(std::string("OnnxModel::run: ") + e.what());
    }

    std::vector<Tensor> result;
    for (auto& value : outputs) {
        const auto info = value.GetTensorTypeAndShapeInfo();
        Tensor t;
        t.shape = info.GetShape();
        const float* data = value.GetTensorData<float>();
        t.data.assign(data, data + info.GetElementCount());
        result.push_back(std::move(t));
    }
    return result;
}

}  // namespace sinter::separation
