#ifndef BLOCK_TYPE_SUPPORTS_FMU_INSTANCE_FMI2_H
#define BLOCK_TYPE_SUPPORTS_FMU_INSTANCE_FMI2_H

#include <fmilib.h>

#include <cmath>
#include <cstdlib>

#include "FMUInstance.h"

namespace BlockTypeSupports::BasicFMUSupport
{
    class FMUInstanceFmi2 : public FMUInstance
    {
    private:
        fmi2_import_t* fmu = nullptr;
        // The FMU keeps a pointer to it
        const fmi2_callback_functions_t callbacks{Logger, std::calloc, std::free, nullptr, nullptr};
        bool isLibraryLoaded = false;

        static void Logger(fmi2_component_environment_t, fmi2_string_t instanceName, fmi2_status_t status, fmi2_string_t, fmi2_string_t message, ...)
        {
            va_list arguments;
            va_start(arguments, message);
            LogMessage(status, instanceName ? instanceName : "", FormatMessage(message, arguments));
            va_end(arguments);
        }

        static double GetStartValue(fmi2_import_variable_t* variable)
        {
            if (!fmi2_import_get_variable_has_start(variable))
            {
                return 0.0;
            }
            switch (fmi2_import_get_variable_base_type(variable))
            {
                case fmi2_base_type_real: return fmi2_import_get_real_variable_start(fmi2_import_get_variable_as_real(variable));
                case fmi2_base_type_int: return fmi2_import_get_integer_variable_start(fmi2_import_get_variable_as_integer(variable));
                case fmi2_base_type_bool: return fmi2_import_get_boolean_variable_start(fmi2_import_get_variable_as_boolean(variable)) ? 1.0 : 0.0;
                case fmi2_base_type_enum: return fmi2_import_get_enum_variable_start(fmi2_import_get_variable_as_enum(variable));
                default: return 0.0;
            }
        }

        static FMUCausality GetCausality(fmi2_import_variable_t* variable)
        {
            switch (fmi2_import_get_causality(variable))
            {
                case fmi2_causality_enu_parameter: return FMUCausality::Parameter;
                case fmi2_causality_enu_input: return FMUCausality::Input;
                case fmi2_causality_enu_output: return FMUCausality::Output;
                default: return FMUCausality::Other;
            }
        }

        void ReadVariables()
        {
            // In the order of the model description, which is the one of the indexes of the dependencies
            auto* variableList = fmi2_import_get_variable_list(this->fmu, 0);
            std::vector<std::string> names;
            for (std::size_t i = 0; i < fmi2_import_get_variable_list_size(variableList); i++)
            {
                auto* variable = fmi2_import_get_variable(variableList, i);
                FMUVariable description;
                description.name = fmi2_import_get_variable_name(variable);
                description.valueReference = fmi2_import_get_variable_vr(variable);
                description.baseType = fmi2_import_get_variable_base_type(variable);
                description.causality = GetCausality(variable);
                description.isNumeric = description.baseType != fmi2_base_type_str;
                description.isContinuous = description.baseType == fmi2_base_type_real && fmi2_import_get_variability(variable) == fmi2_variability_enu_continuous;
                description.startValue = GetStartValue(variable);
                names.push_back(description.name);
                this->variables.emplace(description.name, description);
            }
            fmi2_import_free_variable_list(variableList);

            std::size_t* startIndexes = nullptr;
            std::size_t* dependencies = nullptr;
            char* factorKinds = nullptr;
            fmi2_import_get_outputs_dependencies(this->fmu, &startIndexes, &dependencies, &factorKinds);
            auto* outputList = fmi2_import_get_outputs_list(this->fmu);
            for (std::size_t i = 0; startIndexes != nullptr && i < fmi2_import_get_variable_list_size(outputList); i++)
            {
                auto& output = this->variables.at(fmi2_import_get_variable_name(fmi2_import_get_variable(outputList, i)));
                output.areDirectInputsKnown = true;
                for (std::size_t j = startIndexes[i]; j < startIndexes[i + 1]; j++)
                {
                    if (dependencies[j] == 0)
                    {
                        output.areDirectInputsKnown = false; // Not declared
                    }
                    else if (dependencies[j] <= names.size())
                    {
                        output.directInputs.push_back(names[dependencies[j] - 1]);
                    }
                }
            }
            fmi2_import_free_variable_list(outputList);
        }

        void Release()
        {
            if (this->isInstantiated)
            {
                if (this->isInitialized && !this->hasFailed)
                {
                    fmi2_import_terminate(this->fmu);
                }
                fmi2_import_free_instance(this->fmu);
            }
            if (this->isLibraryLoaded)
            {
                fmi2_import_destroy_dllfmu(this->fmu);
            }
            fmi2_import_free(this->fmu);
        }

    protected:
        double GetRawValue(const FMUVariable& variable) override
        {
            const std::string operation = "get the variable " + variable.name;
            const fmi2_value_reference_t valueReference = variable.valueReference;
            if (variable.baseType == fmi2_base_type_real)
            {
                fmi2_real_t value = 0.0;
                this->CheckStatus(fmi2_import_get_real(this->fmu, &valueReference, 1, &value), operation);
                return value;
            }
            if (variable.baseType == fmi2_base_type_bool)
            {
                fmi2_boolean_t value = fmi2_false;
                this->CheckStatus(fmi2_import_get_boolean(this->fmu, &valueReference, 1, &value), operation);
                return value ? 1.0 : 0.0;
            }
            fmi2_integer_t value = 0;
            this->CheckStatus(fmi2_import_get_integer(this->fmu, &valueReference, 1, &value), operation);
            return value;
        }

        void SetRawValue(const FMUVariable& variable, double value) override
        {
            const std::string operation = "set the variable " + variable.name;
            const fmi2_value_reference_t valueReference = variable.valueReference;
            if (variable.baseType == fmi2_base_type_real)
            {
                this->CheckStatus(fmi2_import_set_real(this->fmu, &valueReference, 1, &value), operation);
            }
            else if (variable.baseType == fmi2_base_type_bool)
            {
                const fmi2_boolean_t booleanValue = value != 0.0 ? fmi2_true : fmi2_false;
                this->CheckStatus(fmi2_import_set_boolean(this->fmu, &valueReference, 1, &booleanValue), operation);
            }
            else
            {
                const fmi2_integer_t integerValue = static_cast<fmi2_integer_t>(std::lround(value));
                this->CheckStatus(fmi2_import_set_integer(this->fmu, &valueReference, 1, &integerValue), operation);
            }
        }

    public:
        static std::vector<FMUInterfaceType> GetInterfaceTypes(fmi_import_context_t* context, const std::string& unpackedPath)
        {
            auto* description = fmi2_import_parse_xml(context, unpackedPath.c_str(), nullptr);
            if (description == nullptr)
            {
                throw std::runtime_error("Could not read the model description of the FMU");
            }
            const auto kind = fmi2_import_get_fmu_kind(description);
            fmi2_import_free(description);
            std::vector<FMUInterfaceType> interfaceTypes;
            if (kind & fmi2_fmu_kind_cs)
            {
                interfaceTypes.push_back(FMUInterfaceType::CoSimulation);
            }
            if (kind & fmi2_fmu_kind_me)
            {
                interfaceTypes.push_back(FMUInterfaceType::ModelExchange);
            }
            return interfaceTypes;
        }

        FMUInstanceFmi2(fmi_import_context_t* context, const std::string& unpackedPath, const std::string& instanceName, FMUInterfaceType interfaceType)
            : FMUInstance(interfaceType)
        {
            this->fmu = fmi2_import_parse_xml(context, unpackedPath.c_str(), nullptr);
            if (this->fmu == nullptr)
            {
                throw std::runtime_error("Could not read the model description of the FMU");
            }
            try
            {
                this->ReadVariables();
                this->continuousStateNumber = fmi2_import_get_number_of_continuous_states(this->fmu);
                this->eventIndicatorNumber = fmi2_import_get_number_of_event_indicators(this->fmu);

                const bool isCoSimulation = interfaceType == FMUInterfaceType::CoSimulation;
                if (fmi2_import_create_dllfmu(this->fmu, isCoSimulation ? fmi2_fmu_kind_cs : fmi2_fmu_kind_me, &this->callbacks) != jm_status_success)
                {
                    throw std::runtime_error("Could not load the library of the FMU");
                }
                this->isLibraryLoaded = true;

                // Without a location, the library gives the resources of the unpacked FMU
                if (fmi2_import_instantiate(this->fmu, instanceName.c_str(), isCoSimulation ? fmi2_cosimulation : fmi2_model_exchange, nullptr, fmi2_false) != jm_status_success)
                {
                    throw std::runtime_error("Could not instantiate the FMU");
                }
                this->isInstantiated = true;
            }
            catch (...)
            {
                this->Release();
                throw;
            }
        }

        ~FMUInstanceFmi2() override
        {
            this->Release();
        }

        void Initialize(double startTime, const std::vector<std::pair<FMUVariable, double>>& startValues) override
        {
            this->CheckStatus(fmi2_import_setup_experiment(this->fmu, fmi2_false, 0.0, startTime, fmi2_false, 0.0), "set up the experiment");
            this->CheckStatus(fmi2_import_enter_initialization_mode(this->fmu), "enter the initialization mode");
            for (const auto& [variable, value] : startValues)
            {
                this->SetValue(variable, value);
            }
            this->CheckStatus(fmi2_import_exit_initialization_mode(this->fmu), "exit the initialization mode");
            this->isInitialized = true;
        }

        bool DoStep(double currentTime, double stepSize) override
        {
            const auto status = fmi2_import_do_step(this->fmu, currentTime, stepSize, fmi2_true);
            if (status == fmi2_status_discard)
            {
                fmi2_boolean_t isTerminated = fmi2_false;
                if (fmi2_import_get_boolean_status(this->fmu, fmi2_terminated, &isTerminated) == fmi2_status_ok && isTerminated)
                {
                    return true;
                }
            }
            this->CheckStatus(status, "do a step");
            return false;
        }

        void SetTime(double time) override
        {
            this->CheckStatus(fmi2_import_set_time(this->fmu, time), "set the time");
        }

        std::vector<double> GetContinuousStates() override
        {
            std::vector<double> states(this->continuousStateNumber);
            this->CheckStatus(fmi2_import_get_continuous_states(this->fmu, states.data(), states.size()), "get the continuous states");
            return states;
        }

        void SetContinuousStates(const std::vector<double>& states) override
        {
            this->CheckStatus(fmi2_import_set_continuous_states(this->fmu, states.data(), states.size()), "set the continuous states");
        }

        std::vector<double> GetDerivatives() override
        {
            std::vector<double> derivatives(this->continuousStateNumber);
            this->CheckStatus(fmi2_import_get_derivatives(this->fmu, derivatives.data(), derivatives.size()), "get the derivatives");
            return derivatives;
        }

        std::vector<double> GetEventIndicators() override
        {
            std::vector<double> indicators(this->eventIndicatorNumber);
            this->CheckStatus(fmi2_import_get_event_indicators(this->fmu, indicators.data(), indicators.size()), "get the event indicators");
            return indicators;
        }

        void CompletedIntegratorStep(bool& isEventNeeded, bool& isTerminateRequested) override
        {
            fmi2_boolean_t enterEventMode = fmi2_false;
            fmi2_boolean_t terminateSimulation = fmi2_false;
            this->CheckStatus(fmi2_import_completed_integrator_step(this->fmu, fmi2_true, &enterEventMode, &terminateSimulation), "complete the integrator step");
            isEventNeeded = enterEventMode;
            isTerminateRequested = terminateSimulation;
        }

        void EnterEventMode() override
        {
            this->CheckStatus(fmi2_import_enter_event_mode(this->fmu), "enter the event mode");
        }

        FMUEventInfo UpdateDiscreteStates() override
        {
            fmi2_event_info_t eventInfo{};
            this->CheckStatus(fmi2_import_new_discrete_states(this->fmu, &eventInfo), "update the discrete states");
            FMUEventInfo result;
            result.isUpdateNeeded = eventInfo.newDiscreteStatesNeeded;
            result.isTerminateRequested = eventInfo.terminateSimulation;
            if (eventInfo.nextEventTimeDefined)
            {
                result.nextEventTime = eventInfo.nextEventTime;
            }
            return result;
        }

        void EnterContinuousTimeMode() override
        {
            this->CheckStatus(fmi2_import_enter_continuous_time_mode(this->fmu), "enter the continuous time mode");
        }
    };
} // namespace BlockTypeSupports::BasicFMUSupport

#endif /* BLOCK_TYPE_SUPPORTS_FMU_INSTANCE_FMI2_H */
