#ifndef BLOCK_TYPE_SUPPORTS_FMU_PORTS_H
#define BLOCK_TYPE_SUPPORTS_FMU_PORTS_H

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <PySysLinkBase/ConfigurationValue.h>
#include <PySysLinkBase/PortsAndSignalValues/InputPort.h>
#include <PySysLinkBase/PortsAndSignalValues/OutputPort.h>
#include <PySysLinkBase/PortsAndSignalValues/SignalValue.h>

#include "FMUInstance.h"

namespace BlockTypeSupports::BasicFMUSupport
{
    // The relation between the ports and parameters of a block and the variables of its FMU
    class FMUPorts
    {
    private:
        std::shared_ptr<FMUInstance> instance;
        std::vector<FMUVariable> inputVariables;
        std::vector<FMUVariable> outputVariables;
        std::vector<std::pair<FMUVariable, double>> parameters;
        std::vector<std::shared_ptr<PySysLinkBase::InputPort>> inputPorts;
        std::vector<std::shared_ptr<PySysLinkBase::OutputPort>> outputPorts;
        std::vector<double> writtenInputs;

        static std::vector<std::string> GetNames(const std::map<std::string, PySysLinkBase::ConfigurationValue>& configuration, const std::string& key)
        {
            if (configuration.find(key) == configuration.end())
            {
                return {};
            }
            return PySysLinkBase::ConfigurationValueManager::TryGetConfigurationValue<std::vector<std::string>>(key, configuration);
        }

        bool HasDirectFeedthrough(const std::string& inputName, bool isDirectWhenUnknown) const
        {
            return std::any_of(this->outputVariables.begin(), this->outputVariables.end(), [&](const FMUVariable& output) {
                return output.areDirectInputsKnown
                           ? std::find(output.directInputs.begin(), output.directInputs.end(), inputName) != output.directInputs.end()
                           : isDirectWhenUnknown;
            });
        }

        double GetInputValue(std::size_t index) const
        {
            return this->inputPorts[index]->GetValue()->TryCastToTyped<double>()->GetPayload();
        }

    public:
        FMUPorts(std::shared_ptr<FMUInstance> instance, const std::map<std::string, PySysLinkBase::ConfigurationValue>& configuration, bool isDirectWhenUnknown)
            : instance(std::move(instance))
        {
            for (const auto& name : GetNames(configuration, "FMUOutputVariables"))
            {
                this->outputVariables.push_back(this->instance->GetVariable(name, FMUCausality::Output));
                this->outputPorts.push_back(std::make_shared<PySysLinkBase::OutputPort>(std::make_shared<PySysLinkBase::SignalValue<double>>(0.0)));
            }
            for (const auto& name : GetNames(configuration, "FMUInputVariables"))
            {
                const auto& variable = this->instance->GetVariable(name, FMUCausality::Input);
                this->inputVariables.push_back(variable);
                this->inputPorts.push_back(std::make_shared<PySysLinkBase::InputPort>(this->HasDirectFeedthrough(name, isDirectWhenUnknown),
                                                                                      std::make_shared<PySysLinkBase::SignalValue<double>>(variable.startValue)));
            }
            for (const auto& name : GetNames(configuration, "FMUParameterNames"))
            {
                this->parameters.push_back({this->instance->GetVariable(name, FMUCausality::Parameter),
                                            PySysLinkBase::ConfigurationValueManager::TryGetConfigurationValue<double>("FMUParameter_" + name, configuration)});
            }
        }

        const std::vector<std::shared_ptr<PySysLinkBase::InputPort>>& GetInputPorts() const { return this->inputPorts; }
        const std::vector<std::shared_ptr<PySysLinkBase::OutputPort>>& GetOutputPorts() const { return this->outputPorts; }

        // When all of them are direct, the inputs are already the ones for the current time when the outputs are computed
        bool AreAllInputsDirect() const
        {
            return std::all_of(this->inputPorts.begin(), this->inputPorts.end(), [](const auto& port) { return port->HasDirectFeedthrough(); });
        }

        void InitializeInstance(double startTime)
        {
            auto startValues = this->parameters;
            this->writtenInputs.resize(this->inputPorts.size());
            for (std::size_t i = 0; i < this->inputPorts.size(); i++)
            {
                this->writtenInputs[i] = this->GetInputValue(i);
                startValues.push_back({this->inputVariables[i], this->writtenInputs[i]});
            }
            this->instance->Initialize(startTime, startValues);
        }

        void WriteAllInputs()
        {
            for (std::size_t i = 0; i < this->inputPorts.size(); i++)
            {
                this->writtenInputs[i] = this->GetInputValue(i);
                this->instance->SetValue(this->inputVariables[i], this->writtenInputs[i]);
            }
        }

        // The discrete inputs of a Model Exchange FMU can only change in event mode
        void WriteContinuousInputs()
        {
            for (std::size_t i = 0; i < this->inputPorts.size(); i++)
            {
                if (this->inputVariables[i].isContinuous)
                {
                    this->writtenInputs[i] = this->GetInputValue(i);
                    this->instance->SetValue(this->inputVariables[i], this->writtenInputs[i]);
                }
            }
        }

        bool HaveDiscreteInputsChanged() const
        {
            for (std::size_t i = 0; i < this->inputPorts.size(); i++)
            {
                if (!this->inputVariables[i].isContinuous && this->GetInputValue(i) != this->writtenInputs[i])
                {
                    return true;
                }
            }
            return false;
        }

        void ReadOutputs()
        {
            for (std::size_t i = 0; i < this->outputPorts.size(); i++)
            {
                this->outputPorts[i]->SetValue(std::make_shared<PySysLinkBase::SignalValue<double>>(this->instance->GetValue(this->outputVariables[i])));
            }
        }
    };
} // namespace BlockTypeSupports::BasicFMUSupport

#endif /* BLOCK_TYPE_SUPPORTS_FMU_PORTS_H */
