#ifndef BLOCK_TYPE_SUPPORTS_FMU_SIMULATION_BLOCK_FMU_MODEL_EXCHANGE_H
#define BLOCK_TYPE_SUPPORTS_FMU_SIMULATION_BLOCK_FMU_MODEL_EXCHANGE_H

#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <PySysLinkBase/BlockEvents/StopSimulationBlockEvent.h>
#include <PySysLinkBase/ContinuousAndOde/ISimulationBlockWithContinuousStates.h>
#include <PySysLinkBase/SampleTime.h>

#include "FMUDefinition.h"
#include "FMUPorts.h"

namespace BlockTypeSupports::BasicFMUSupport
{
    // Continuous block, the states of the FMU are integrated by the solver of the simulation
    class SimulationBlockFMUModelExchange : public PySysLinkBase::ISimulationBlockWithContinuousStates
    {
    private:
        std::shared_ptr<const FMUDefinition> definition;
        std::shared_ptr<FMUInstance> instance;
        mutable FMUPorts ports; // The solver also asks for derivatives and events, that are const, with new inputs
        std::shared_ptr<PySysLinkBase::SampleTime> sampleTime;

        std::vector<double> states;
        std::vector<double> indicators;
        double nextEventTime = std::numeric_limits<double>::infinity();
        double lastTime = 0.0;
        bool isInitialized = false;

        void SetInstanceTo(double time, const std::vector<double>& states) const
        {
            this->instance->SetTime(time);
            if (!states.empty())
            {
                this->instance->SetContinuousStates(states);
            }
            this->ports.WriteContinuousInputs();
        }

        void Initialize(double time)
        {
            this->ports.InitializeInstance(time);
            this->lastTime = time;
            this->UpdateDiscreteStates(time);
            this->isInitialized = true;
        }

        // The FMU has to be in event mode
        void UpdateDiscreteStates(double time)
        {
            constexpr int maximumIterations = 1000;
            FMUEventInfo eventInfo;
            int iterations = 0;
            do
            {
                if (iterations++ == maximumIterations)
                {
                    throw std::runtime_error("The events of the FMU do not converge");
                }
                eventInfo = this->instance->UpdateDiscreteStates();
                if (eventInfo.isTerminateRequested)
                {
                    this->RequestStop(time);
                }
            } while (eventInfo.isUpdateNeeded && !eventInfo.isTerminateRequested);

            this->nextEventTime = eventInfo.nextEventTime;
            this->instance->EnterContinuousTimeMode();
            if (!this->states.empty())
            {
                this->states = this->instance->GetContinuousStates();
            }
            if (!this->indicators.empty())
            {
                this->indicators = this->instance->GetEventIndicators();
            }
        }

        // Does nothing if everything until this time has already been handled
        void HandleEvents(double time)
        {
            // Time events, at their own time because the solver finds them with a tolerance
            while (this->nextEventTime <= time)
            {
                const double eventTime = this->nextEventTime;
                this->SetInstanceTo(eventTime, this->states);
                this->CompleteStep(eventTime);
                this->ProcessEvent(eventTime);
                if (this->nextEventTime <= eventTime)
                {
                    throw std::runtime_error("The FMU asks again for the same time event");
                }
            }

            this->SetInstanceTo(time, this->states);
            bool isEventNeeded = this->CompleteStep(time);
            isEventNeeded = isEventNeeded || this->ports.HaveDiscreteInputsChanged();
            if (!this->indicators.empty())
            {
                const auto newIndicators = this->instance->GetEventIndicators();
                for (std::size_t i = 0; i < newIndicators.size(); i++)
                {
                    isEventNeeded = isEventNeeded || (newIndicators[i] < 0) != (this->indicators[i] < 0);
                }
                this->indicators = newIndicators;
            }
            if (isEventNeeded)
            {
                this->ProcessEvent(time);
            }
        }

        bool CompleteStep(double time)
        {
            if (time <= this->lastTime)
            {
                return false;
            }
            this->lastTime = time;
            bool isEventNeeded = false;
            bool isTerminateRequested = false;
            this->instance->CompletedIntegratorStep(isEventNeeded, isTerminateRequested);
            if (isTerminateRequested)
            {
                this->RequestStop(time);
            }
            return isEventNeeded;
        }

        void ProcessEvent(double time)
        {
            this->instance->EnterEventMode();
            this->ports.WriteAllInputs();
            this->UpdateDiscreteStates(time);
        }

        void RequestStop(double time)
        {
            this->NotifyEvent(std::make_shared<PySysLinkBase::StopSimulationBlockEvent>(time, "The FMU of block " + this->GetDescription() + " asked to end the simulation"));
        }

        static int GetSolverGroup(const std::map<std::string, PySysLinkBase::ConfigurationValue>& configuration)
        {
            const std::string name = "ContinuousSampleTimeGroup";
            return configuration.count(name) ? PySysLinkBase::ConfigurationValueManager::TryGetConfigurationValue<int>(name, configuration) : 0;
        }

    public:
        SimulationBlockFMUModelExchange(std::shared_ptr<const FMUDefinition> definition, std::map<std::string, PySysLinkBase::ConfigurationValue> configuration,
                                        std::shared_ptr<PySysLinkBase::IBlockEventsHandler> eventHandler)
            : ISimulationBlockWithContinuousStates(configuration, eventHandler), definition(std::move(definition)),
              instance(this->definition->CreateInstance(this->GetName().empty() ? this->GetId() : this->GetName(), FMUInterfaceType::ModelExchange)),
              ports(this->instance, configuration, true),
              sampleTime(std::make_shared<PySysLinkBase::SampleTime>(PySysLinkBase::SampleTimeType::continuous, GetSolverGroup(configuration))),
              states(this->instance->GetContinuousStateNumber(), 0.0), indicators(this->instance->GetEventIndicatorNumber(), 0.0)
        {
            if (configuration.count("SampleTime") && PySysLinkBase::ConfigurationValueManager::TryGetConfigurationValue<double>("SampleTime", configuration) != -1.0)
            {
                throw std::invalid_argument("A Model Exchange FMU is continuous, so its SampleTime must be -1");
            }
        }

        const std::shared_ptr<PySysLinkBase::SampleTime> GetSampleTime() const override { return this->sampleTime; }
        void SetSampleTime(std::shared_ptr<PySysLinkBase::SampleTime> sampleTime) override { this->sampleTime = sampleTime; }
        std::vector<std::shared_ptr<PySysLinkBase::InputPort>> GetInputPorts() const override { return this->ports.GetInputPorts(); }
        const std::vector<std::shared_ptr<PySysLinkBase::OutputPort>> GetOutputPorts() const override { return this->ports.GetOutputPorts(); }

        const std::vector<std::shared_ptr<PySysLinkBase::OutputPort>> _ComputeOutputsOfBlock(const std::shared_ptr<PySysLinkBase::SampleTime> sampleTime, double currentTime, bool isMinorStep) override
        {
            if (!this->isInitialized)
            {
                this->Initialize(currentTime);
            }

            // The outputs after the events are better, but the events need the inputs for this time. If they may still
            // change, the events wait until the update of the states.
            if (!isMinorStep && this->ports.AreAllInputsDirect())
            {
                this->HandleEvents(currentTime);
            }
            this->SetInstanceTo(currentTime, this->states);
            this->ports.ReadOutputs();
            return this->ports.GetOutputPorts();
        }

        void UpdateStates(const std::shared_ptr<PySysLinkBase::SampleTime> sampleTime, double currentTime) override
        {
            this->HandleEvents(currentTime);
        }

        const std::vector<double> GetContinuousStates() const override { return this->states; }
        void SetContinuousStates(std::vector<double> newStates) override { this->states = newStates; }

        const std::vector<double> GetContinuousStateDerivatives(const std::shared_ptr<PySysLinkBase::SampleTime> sampleTime, double currentTime) const override
        {
            if (this->states.empty())
            {
                return {};
            }
            this->SetInstanceTo(currentTime, this->states);
            return this->instance->GetDerivatives();
        }

        const std::vector<std::pair<double, double>> GetEvents(const std::shared_ptr<PySysLinkBase::SampleTime> sampleTime, double eventTime, std::vector<double> eventTimeStates, bool includeKnownEvents = false) const override
        {
            std::vector<std::pair<double, double>> events;
            if (!this->indicators.empty())
            {
                this->SetInstanceTo(eventTime, eventTimeStates);
                for (const double indicator : this->instance->GetEventIndicators())
                {
                    events.push_back({indicator, 0.0});
                }
            }
            // The number of events cannot change, so there is always one for the time events
            events.push_back({this->nextEventTime == std::numeric_limits<double>::infinity() ? -1.0 : eventTime - this->nextEventTime, 0.0});
            return events;
        }

        bool _TryUpdateConfigurationValue(std::string keyName, PySysLinkBase::ConfigurationValue value) override
        {
            return false;
        }
    };
} // namespace BlockTypeSupports::BasicFMUSupport

#endif /* BLOCK_TYPE_SUPPORTS_FMU_SIMULATION_BLOCK_FMU_MODEL_EXCHANGE_H */
