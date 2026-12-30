#ifndef BLOCK_TYPE_SUPPORTS_FMU_SIMULATION_BLOCK_FMU_CO_SIMULATION_H
#define BLOCK_TYPE_SUPPORTS_FMU_SIMULATION_BLOCK_FMU_CO_SIMULATION_H

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include <PySysLinkBase/BlockEvents/StopSimulationBlockEvent.h>
#include <PySysLinkBase/ISimulationBlock.h>
#include <PySysLinkBase/SampleTime.h>

#include "FMUDefinition.h"
#include "FMUPorts.h"

namespace BlockTypeSupports::BasicFMUSupport
{
    // Discrete block, the FMU has its own solver. The step from one time hit to the next one is done at the beginning of the
    // next one, with the inputs of the first one held. So the outputs are always the ones for the current time.
    class SimulationBlockFMUCoSimulation : public PySysLinkBase::ISimulationBlock
    {
    private:
        std::shared_ptr<const FMUDefinition> definition;
        std::shared_ptr<FMUInstance> instance;
        FMUPorts ports;
        std::shared_ptr<PySysLinkBase::SampleTime> sampleTime;

        bool isInitialized = false;
        double lastTime = 0.0;

        static std::shared_ptr<PySysLinkBase::SampleTime> CreateSampleTime(const std::map<std::string, PySysLinkBase::ConfigurationValue>& configuration)
        {
            const double period = configuration.count("SampleTime") ? PySysLinkBase::ConfigurationValueManager::TryGetConfigurationValue<double>("SampleTime", configuration) : -1.0;
            if (period == -1.0)
            {
                return std::make_shared<PySysLinkBase::SampleTime>(PySysLinkBase::SampleTimeType::inherited, std::vector<PySysLinkBase::SampleTimeType>{PySysLinkBase::SampleTimeType::discrete});
            }
            if (period <= 0.0)
            {
                throw std::invalid_argument("SampleTime must be greater than 0 or equal to -1 for inherited sample time.");
            }
            return std::make_shared<PySysLinkBase::SampleTime>(PySysLinkBase::SampleTimeType::discrete, period);
        }

    public:
        SimulationBlockFMUCoSimulation(std::shared_ptr<const FMUDefinition> definition, std::map<std::string, PySysLinkBase::ConfigurationValue> configuration,
                                       std::shared_ptr<PySysLinkBase::IBlockEventsHandler> eventHandler)
            : ISimulationBlock(configuration, eventHandler), definition(std::move(definition)),
              instance(this->definition->CreateInstance(this->GetName().empty() ? this->GetId() : this->GetName(), FMUInterfaceType::CoSimulation)),
              ports(this->instance, configuration, false), sampleTime(CreateSampleTime(configuration))
        {}

        const std::shared_ptr<PySysLinkBase::SampleTime> GetSampleTime() const override { return this->sampleTime; }
        void SetSampleTime(std::shared_ptr<PySysLinkBase::SampleTime> sampleTime) override { this->sampleTime = sampleTime; }
        std::vector<std::shared_ptr<PySysLinkBase::InputPort>> GetInputPorts() const override { return this->ports.GetInputPorts(); }
        const std::vector<std::shared_ptr<PySysLinkBase::OutputPort>> GetOutputPorts() const override { return this->ports.GetOutputPorts(); }

        const std::vector<std::shared_ptr<PySysLinkBase::OutputPort>> _ComputeOutputsOfBlock(const std::shared_ptr<PySysLinkBase::SampleTime> sampleTime, double currentTime, bool isMinorStep) override
        {
            if (!this->isInitialized)
            {
                this->ports.InitializeInstance(currentTime);
                this->isInitialized = true;
                this->lastTime = currentTime;
            }
            else if (currentTime > this->lastTime)
            {
                // The sample time without the rounding of the times, because some FMUs only accept a fixed step
                double stepSize = currentTime - this->lastTime;
                const double period = sampleTime->GetDiscreteSampleTime();
                if (std::abs(stepSize - period) < 1e-9 * std::max(period, std::abs(currentTime)))
                {
                    stepSize = period;
                }
                if (this->instance->DoStep(this->lastTime, stepSize))
                {
                    this->NotifyEvent(std::make_shared<PySysLinkBase::StopSimulationBlockEvent>(currentTime, "The FMU of block " + this->GetDescription() + " asked to end the simulation"));
                }
                this->lastTime = currentTime;
            }
            else if (currentTime < this->lastTime)
            {
                throw std::runtime_error("A Co-Simulation FMU cannot go back in time");
            }

            this->ports.WriteAllInputs();
            this->ports.ReadOutputs();
            return this->ports.GetOutputPorts();
        }

        void UpdateStates(const std::shared_ptr<PySysLinkBase::SampleTime> sampleTime, double currentTime) override
        {
            this->ports.WriteAllInputs();
        }

        bool _TryUpdateConfigurationValue(std::string keyName, PySysLinkBase::ConfigurationValue value) override
        {
            return false;
        }
    };
} // namespace BlockTypeSupports::BasicFMUSupport

#endif /* BLOCK_TYPE_SUPPORTS_FMU_SIMULATION_BLOCK_FMU_CO_SIMULATION_H */
