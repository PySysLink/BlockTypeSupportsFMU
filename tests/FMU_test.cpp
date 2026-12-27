#include <gtest/gtest.h>

#include <PySysLinkBase/BlockEventsHandler.h>
#include <PySysLinkBase/SimulationManager.h>
#include <PySysLinkBase/SimulationModel.h>
#include <PySysLinkBase/SpdlogManager.h>

#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "BlockFactoryFMU.h"

// Simulates the reference FMUs of the Modelica Association in all the FMI versions, with Co-Simulation and Model Exchange

using namespace PySysLinkBase;
using BlockTypeSupports::BasicFMUSupport::BlockFactoryFMU;
using Configuration = std::map<std::string, ConfigurationValue>;

namespace
{
    struct Results
    {
        std::vector<double> times;
        std::map<std::string, std::vector<double>> outputs;
    };

    // A function of time, connected to an input of the FMU
    class Source : public ISimulationBlock
    {
        private:
            std::shared_ptr<SampleTime> sampleTime;
            std::function<double(double)> function;
            std::vector<std::shared_ptr<OutputPort>> outputPorts = {std::make_shared<OutputPort>(std::make_shared<SignalValue<double>>(0.0))};

        public:
            Source(const std::string& id, std::shared_ptr<SampleTime> sampleTime, std::function<double(double)> function, std::shared_ptr<IBlockEventsHandler> handler)
                : ISimulationBlock({{"Id", id}, {"Name", id}, {"InputPortNumber", 0}, {"OutputPortNumber", 1}, {"InputPortTypes", std::vector<std::string>{}},
                                    {"OutputPortTypes", std::vector<std::string>{"FullySupportedSignalValue.double"}}}, handler),
                  sampleTime(sampleTime), function(function) {}

            const std::shared_ptr<SampleTime> GetSampleTime() const override { return this->sampleTime; }
            void SetSampleTime(std::shared_ptr<SampleTime> newSampleTime) override { this->sampleTime = newSampleTime; }
            std::vector<std::shared_ptr<InputPort>> GetInputPorts() const override { return {}; }
            const std::vector<std::shared_ptr<OutputPort>> GetOutputPorts() const override { return this->outputPorts; }
            bool _TryUpdateConfigurationValue(std::string, ConfigurationValue) override { return false; }

            const std::vector<std::shared_ptr<OutputPort>> _ComputeOutputsOfBlock(const std::shared_ptr<SampleTime>, double currentTime, bool) override
            {
                this->outputPorts[0]->SetValue(std::make_shared<SignalValue<double>>(this->function(currentTime)));
                return this->outputPorts;
            }
    };

    std::string GetFmuPath(const std::string& directory, const std::string& model)
    {
        return std::string(REFERENCE_FMUS_DIR) + "/" + directory + "/fmus/" + model + ".fmu";
    }

    void ConfigureLogger()
    {
        if (!spdlog::get("default_pysyslink"))
        {
            SpdlogManager::ConfigureDefaultLogger();
        }
        SpdlogManager::SetLogLevel(LogLevel::off);
        BlockTypeSupports::BasicFMUSupport::LoggerInstance::SetLogger(spdlog::get("default_pysyslink"));
    }

    // One FMU, with a source in each input
    struct FMUSimulation
    {
        std::string path;
        std::string interfaceType = "Automatic";
        double sampleTime = -1;
        double stopTime = 1;
        double maximumTimeStep = 0.1;
        std::vector<std::string> outputs;
        std::map<std::string, std::function<double(double)>> inputs = {};
        std::map<std::string, double> parameters = {};

        std::shared_ptr<ISimulationBlock> CreateBlock(std::shared_ptr<BlockFactoryFMU> factory, const std::string& id, std::shared_ptr<IBlockEventsHandler> handler) const
        {
            const std::string type = "FullySupportedSignalValue.double";
            std::vector<std::string> inputNames;
            std::vector<std::string> parameterNames;
            Configuration configuration;
            for (const auto& [name, function] : this->inputs)
            {
                inputNames.push_back(name);
            }
            for (const auto& [name, value] : this->parameters)
            {
                parameterNames.push_back(name);
                configuration["FMUParameter_" + name] = value;
            }
            configuration["Id"] = id;
            configuration["Name"] = id;
            configuration["InputPortNumber"] = static_cast<int>(inputNames.size());
            configuration["OutputPortNumber"] = static_cast<int>(this->outputs.size());
            configuration["InputPortTypes"] = std::vector<std::string>(inputNames.size(), type);
            configuration["OutputPortTypes"] = std::vector<std::string>(this->outputs.size(), type);
            configuration["FMUPath"] = this->path;
            configuration["InterfaceType"] = this->interfaceType;
            configuration["FMUInputVariables"] = inputNames;
            configuration["FMUOutputVariables"] = this->outputs;
            configuration["FMUParameterNames"] = parameterNames;
            configuration["SampleTime"] = this->sampleTime;
            return factory->CreateBlock(configuration, handler);
        }

        Results Run() const
        {
            auto handler = std::make_shared<BlockEventsHandler>();
            auto fmu = this->CreateBlock(std::make_shared<BlockFactoryFMU>(Configuration{}), "fmu", handler);
            std::vector<std::shared_ptr<ISimulationBlock>> blocks = {fmu};
            std::vector<std::shared_ptr<PortLink>> links;
            const auto sourceSampleTime = fmu->GetSampleTime()->GetSampleTimeType() == SampleTimeType::continuous
                ? fmu->GetSampleTime() : std::make_shared<SampleTime>(SampleTimeType::discrete, this->sampleTime);
            for (const auto& [name, function] : this->inputs)
            {
                blocks.push_back(std::make_shared<Source>("source_" + name, sourceSampleTime, function, handler));
                links.push_back(std::make_shared<PortLink>(blocks.back(), fmu, 0, static_cast<int>(links.size())));
            }

            Results results;
            fmu->RegisterCalculateOutputCallbacks([&](const std::string, const std::vector<std::shared_ptr<OutputPort>> ports, std::shared_ptr<SampleTime>, double time) {
                results.times.push_back(time);
                for (std::size_t i = 0; i < ports.size(); i++)
                {
                    results.outputs[this->outputs[i]].push_back(ports[i]->GetValue()->TryCastToTyped<double>()->GetPayload());
                }
            });

            auto options = std::make_shared<SimulationOptions>();
            options->startTime = 0.0;
            options->stopTime = this->stopTime;
            options->solversConfiguration["default"] = {
                {"Type", std::string("odeint")}, {"ControlledSolver", std::string("runge_kutta_dopri5")},
                {"AbsoluteTolerance", 1e-9}, {"RelativeTolerance", 1e-9}, {"ActivateEvents", true}, {"MaximumTimeStep", this->maximumTimeStep}};
            auto model = std::make_shared<SimulationModel>(blocks, links, handler);
            model->GetOrderedBlocks();
            model->PropagateSampleTimes();
            SimulationManager(model, options).RunSimulation();
            return results;
        }
    };

    struct Variant
    {
        std::string name;
        std::string directory;
        std::string interfaceType;
    };

    void PrintTo(const Variant& variant, std::ostream* stream) { *stream << variant.name; }

    class FMU : public testing::TestWithParam<Variant>
    {
        protected:
            void SetUp() override { ConfigureLogger(); }

            bool IsModelExchange() const { return GetParam().interfaceType == "ModelExchange"; }

            FMUSimulation Create(const std::string& model, double period, std::vector<std::string> outputs) const
            {
                FMUSimulation simulation;
                simulation.path = GetFmuPath(GetParam().directory, model);
                simulation.interfaceType = GetParam().interfaceType;
                simulation.sampleTime = this->IsModelExchange() ? -1 : period;
                simulation.outputs = outputs;
                return simulation;
            }
    };

    const std::vector<Variant> variants = {
        {"Fmi1CoSimulation", "fmi1_cs", "CoSimulation"}, {"Fmi1ModelExchange", "fmi1_me", "ModelExchange"},
        {"Fmi2CoSimulation", "fmi2", "CoSimulation"}, {"Fmi2ModelExchange", "fmi2", "ModelExchange"},
        {"Fmi3CoSimulation", "fmi3", "CoSimulation"}, {"Fmi3ModelExchange", "fmi3", "ModelExchange"}};

    INSTANTIATE_TEST_SUITE_P(Versions, FMU, testing::ValuesIn(variants), [](const auto& info) { return info.param.name; });
}

// der(x) = -k x, x(0) = 1
TEST_P(FMU, Dahlquist)
{
    auto simulation = this->Create("Dahlquist", 0.1, {"x"});
    simulation.stopTime = 2;
    simulation.parameters = {{"k", 1.5}};
    const auto results = simulation.Run();

    ASSERT_GE(results.times.size(), 21u);
    EXPECT_DOUBLE_EQ(results.times.back(), 2.0);
    for (std::size_t i = 0; i < results.times.size(); i++)
    {
        // The Co-Simulation FMU has a forward Euler solver with a step of 0.1 s
        const double expected = this->IsModelExchange() ? std::exp(-1.5 * results.times[i]) : std::pow(1 - 0.15, i);
        EXPECT_NEAR(results.outputs.at("x")[i], expected, 1e-7) << "at " << results.times[i];
    }
}

// The outputs have the inputs of the same time, for all the types of variables
TEST_P(FMU, Feedthrough)
{
    auto simulation = this->Create("Feedthrough", 0.1, {"Float64_continuous_output", "Float64_discrete_output", "Int32_output", "Boolean_output", "Enumeration_output"});
    simulation.inputs = {{"Float64_continuous_input", [](double time) { return std::sin(time); }},
                         {"Float64_discrete_input", [](double time) { return time < 0.45 ? 1.5 : -2.5; }},
                         {"Int32_input", [](double time) { return std::floor(time / 0.25); }},
                         {"Boolean_input", [](double time) { return time > 0.35 ? 1.0 : 0.0; }},
                         {"Enumeration_input", [](double time) { return time > 0.75 ? 2.0 : 1.0; }}};
    const auto results = simulation.Run();

    ASSERT_GE(results.times.size(), 11u);
    for (std::size_t i = 0; i < results.times.size(); i++)
    {
        const double time = results.times[i];
        EXPECT_NEAR(results.outputs.at("Float64_continuous_output")[i], std::sin(time), 1e-12) << "at " << time;
        EXPECT_EQ(results.outputs.at("Float64_discrete_output")[i], time < 0.45 ? 1.5 : -2.5) << "at " << time;
        EXPECT_EQ(results.outputs.at("Int32_output")[i], std::floor(time / 0.25)) << "at " << time;
        EXPECT_EQ(results.outputs.at("Boolean_output")[i], time > 0.35 ? 1.0 : 0.0) << "at " << time;
        EXPECT_EQ(results.outputs.at("Enumeration_output")[i], time > 0.75 ? 2.0 : 1.0) << "at " << time;
    }
}

// State events, that change the states
TEST_P(FMU, BouncingBall)
{
    auto simulation = this->Create("BouncingBall", 0.01, {"h", "v"});
    simulation.stopTime = 2;
    simulation.maximumTimeStep = 0.01;
    const auto results = simulation.Run();

    ASSERT_GE(results.times.size(), 201u);
    const double gravity = 9.81;
    const double restitution = 0.7;
    double bounceTime = 0;         // Of the start of the current parabola
    double bounceSpeed = 0;
    double nextBounceTime = std::sqrt(2 / gravity);
    int bounces = 0;
    for (std::size_t i = 0; i < results.times.size(); i++)
    {
        const double time = results.times[i];
        while (time >= nextBounceTime)
        {
            bounceSpeed = restitution * (bounces == 0 ? gravity * nextBounceTime : bounceSpeed);
            bounceTime = nextBounceTime;
            nextBounceTime += 2 * bounceSpeed / gravity;
            bounces++;
        }
        const double elapsed = time - bounceTime;
        const double height = (bounces == 0 ? 1.0 : 0.0) + bounceSpeed * elapsed - gravity * elapsed * elapsed / 2;
        // The Co-Simulation FMU has a forward Euler solver with a step of 1 ms and no event location
        EXPECT_NEAR(results.outputs.at("h")[i], height, this->IsModelExchange() ? 2e-5 : 4e-2) << "at " << time;
    }
    EXPECT_GE(bounces, 4);
}

// Time events. The FMU asks to end the simulation when the counter is 10, except the FMI 1.0 Co-Simulation one, that has no
// way to do it.
TEST_P(FMU, Stair)
{
    auto simulation = this->Create("Stair", 0.5, {"counter"});
    simulation.stopTime = GetParam().directory == "fmi1_cs" ? 9 : 20;
    simulation.maximumTimeStep = 0.5;
    const auto results = simulation.Run();

    ASSERT_GE(results.times.size(), 19u);
    EXPECT_NEAR(results.times.back(), 9.0, 2e-6);
    for (std::size_t i = 0; i < results.times.size(); i++)
    {
        EXPECT_EQ(results.outputs.at("counter")[i], std::floor(results.times[i]) + 1) << "at " << results.times[i];
    }
}

TEST_P(FMU, VanDerPol)
{
    auto simulation = this->Create("VanDerPol", 0.01, {"x0", "x1"});
    simulation.stopTime = 5;
    const auto results = simulation.Run();
    ASSERT_GE(results.times.size(), 51u);
    EXPECT_DOUBLE_EQ(results.times.back(), 5.0);

    // Independent solution, with the solver of the Co-Simulation FMU (forward Euler, 0.01 s) or an accurate one
    auto derivatives = [](const std::pair<double, double>& x) { return std::make_pair(x.second, (1 - x.first * x.first) * x.second - x.first); };
    std::pair<double, double> x{2, 0};
    for (int i = 0; i < 500; i++)
    {
        if (!this->IsModelExchange())
        {
            ASSERT_NEAR(results.outputs.at("x0")[i], x.first, 1e-9) << "at " << results.times[i];
            const auto k = derivatives(x);
            x = {x.first + 0.01 * k.first, x.second + 0.01 * k.second};
            continue;
        }
        const double h = 0.01;
        const auto k1 = derivatives(x);
        const auto k2 = derivatives({x.first + h / 2 * k1.first, x.second + h / 2 * k1.second});
        const auto k3 = derivatives({x.first + h / 2 * k2.first, x.second + h / 2 * k2.second});
        const auto k4 = derivatives({x.first + h * k3.first, x.second + h * k3.second});
        x = {x.first + h / 6 * (k1.first + 2 * k2.first + 2 * k3.first + k4.first), x.second + h / 6 * (k1.second + 2 * k2.second + 2 * k3.second + k4.second)};
    }
    EXPECT_NEAR(results.outputs.at("x0").back(), x.first, 1e-6);
    EXPECT_NEAR(results.outputs.at("x1").back(), x.second, 1e-6);
}

// The FMU reads a file of its resources
TEST_P(FMU, Resource)
{
    if (GetParam().directory == "fmi1_me")
    {
        GTEST_SKIP() << "FMI 1.0 Model Exchange has no resources";
    }
    auto simulation = this->Create("Resource", 1, {"y"});
    EXPECT_EQ(simulation.Run().outputs.at("y").front(), 97);
}

TEST_P(FMU, SeveralInstancesOfTheSameFile)
{
    auto factory = std::make_shared<BlockFactoryFMU>(Configuration{});
    auto handler = std::make_shared<BlockEventsHandler>();
    auto first = this->Create("Dahlquist", 0.1, {"x"});
    auto second = first;
    first.parameters = {{"k", 1.0}};
    second.parameters = {{"k", 2.0}};
    auto firstBlock = first.CreateBlock(factory, "first", handler);
    auto secondBlock = second.CreateBlock(factory, "second", handler);
    if (this->IsModelExchange())
    {
        for (const auto& [block, k] : {std::make_pair(firstBlock, 1.0), std::make_pair(secondBlock, 2.0)})
        {
            block->ComputeOutputsOfBlock(block->GetSampleTime(), 0.0);
            auto continuousBlock = std::dynamic_pointer_cast<ISimulationBlockWithContinuousStates>(block);
            EXPECT_EQ(continuousBlock->GetContinuousStateDerivatives(block->GetSampleTime(), 0.0), std::vector<double>{-k});
        }
    }
    else
    {
        for (double time : {0.0, 0.1})
        {
            firstBlock->ComputeOutputsOfBlock(firstBlock->GetSampleTime(), time);
            secondBlock->ComputeOutputsOfBlock(secondBlock->GetSampleTime(), time);
        }
        EXPECT_NEAR(firstBlock->GetOutputPorts()[0]->GetValue()->TryCastToTyped<double>()->GetPayload(), 0.9, 1e-12);
        EXPECT_NEAR(secondBlock->GetOutputPorts()[0]->GetValue()->TryCastToTyped<double>()->GetPayload(), 0.8, 1e-12);
    }
}

TEST_P(FMU, DirectFeedthrough)
{
    auto simulation = this->Create("Feedthrough", 0.1, {"Int32_output"});
    simulation.inputs = {{"Float64_continuous_input", {}}, {"Int32_input", {}}};
    const auto ports = simulation.CreateBlock(std::make_shared<BlockFactoryFMU>(Configuration{}), "fmu", std::make_shared<BlockEventsHandler>())->GetInputPorts();
    // The dependencies are not declared in the FMI 1.0 FMUs, and then an output depends on all the inputs
    EXPECT_EQ(ports[0]->HasDirectFeedthrough(), GetParam().directory.rfind("fmi1", 0) == 0);
    EXPECT_TRUE(ports[1]->HasDirectFeedthrough());
}

class FMUConfiguration : public testing::Test
{
    protected:
        void SetUp() override { ConfigureLogger(); }

        void ExpectError(const FMUSimulation& simulation, const std::string& message)
        {
            try
            {
                simulation.CreateBlock(std::make_shared<BlockFactoryFMU>(Configuration{}), "fmu", std::make_shared<BlockEventsHandler>());
                ADD_FAILURE() << "There was no error, expected: " << message;
            }
            catch (const std::exception& e)
            {
                EXPECT_NE(std::string(e.what()).find(message), std::string::npos) << e.what();
            }
        }
};

TEST_F(FMUConfiguration, AutomaticInterfaceType)
{
    auto isContinuous = [](const std::string& directory) {
        FMUSimulation simulation;
        simulation.path = GetFmuPath(directory, "Dahlquist");
        auto block = simulation.CreateBlock(std::make_shared<BlockFactoryFMU>(Configuration{}), "fmu", std::make_shared<BlockEventsHandler>());
        return block->GetSampleTime()->GetSampleTimeType() == SampleTimeType::continuous;
    };
    EXPECT_FALSE(isContinuous("fmi1_cs"));
    EXPECT_TRUE(isContinuous("fmi1_me"));
    EXPECT_FALSE(isContinuous("fmi2"));
    EXPECT_FALSE(isContinuous("fmi3"));
}

TEST_F(FMUConfiguration, Errors)
{
    FMUSimulation simulation;
    simulation.path = "missing.fmu";
    this->ExpectError(simulation, "Could not open the FMU missing.fmu");
    simulation.path = __FILE__;
    this->ExpectError(simulation, "Could not open the FMU");

    simulation.path = GetFmuPath("fmi1_me", "Dahlquist");
    simulation.interfaceType = "CoSimulation";
    this->ExpectError(simulation, "does not have Co-Simulation");
    simulation.path = GetFmuPath("fmi1_cs", "Dahlquist");
    simulation.interfaceType = "ModelExchange";
    this->ExpectError(simulation, "does not have Model Exchange");
    simulation.interfaceType = "Other";
    this->ExpectError(simulation, "InterfaceType must be");

    simulation.path = GetFmuPath("fmi2", "Feedthrough");
    simulation.interfaceType = "ModelExchange";
    simulation.sampleTime = 0.1;
    this->ExpectError(simulation, "SampleTime must be -1");
    simulation.interfaceType = "CoSimulation";
    simulation.sampleTime = 0;
    this->ExpectError(simulation, "SampleTime must be greater than 0");

    simulation.sampleTime = 0.1;
    simulation.outputs = {"missing"};
    this->ExpectError(simulation, "FMU variable not found: missing");
    simulation.outputs = {"Int32_input"};
    this->ExpectError(simulation, "Int32_input is not an output");
    simulation.outputs = {"String_output"};
    this->ExpectError(simulation, "no numeric type");
    simulation.outputs = {};
    simulation.parameters = {{"Int32_input", 1.0}};
    this->ExpectError(simulation, "Int32_input is not a parameter");
}

TEST_F(FMUConfiguration, ArraysAreNotSupported)
{
    FMUSimulation simulation;
    simulation.path = GetFmuPath("fmi3", "StateSpace");
    simulation.sampleTime = 0.1;
    simulation.outputs = {"y"};
    this->ExpectError(simulation, "The FMU variable y is an array");
    simulation.outputs = {};
    simulation.sampleTime = -1;
    simulation.interfaceType = "ModelExchange";
    this->ExpectError(simulation, "continuous states that are arrays");
}
