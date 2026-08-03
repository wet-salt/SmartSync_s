#include "navigation_manager.h"

NavigationManager navigation_manager;

void NavigationManager::begin_request(const String& request_id) {
    session_.clear();
    session_.request_id = request_id;
    current_step_index_ = 0;
    current_node_code_ = "";
    state_ = NavigationState::REQUESTING;
}

bool NavigationManager::start(const NavigationSession& session) {
    if (session.session_id.isEmpty() || session.steps.empty()) {
        state_ = NavigationState::REQUEST_FAILED;
        return false;
    }
    session_ = session;
    current_step_index_ = 0;
    current_node_code_ = session_.from_node_code;
    state_ = NavigationState::NAVIGATING;
    return true;
}

void NavigationManager::fail() {
    state_ = NavigationState::REQUEST_FAILED;
}

void NavigationManager::cancel() {
    state_ = NavigationState::CANCELLED;
}

void NavigationManager::complete() {
    state_ = NavigationState::COMPLETED;
}

void NavigationManager::expire() {
    state_ = NavigationState::EXPIRED;
}

void NavigationManager::mark_failed() {
    state_ = NavigationState::FAILED;
}

NavigationAdvanceResult NavigationManager::observe_node(
    const String& node_code) {
    if (state_ != NavigationState::NAVIGATING || node_code.isEmpty()) {
        return NavigationAdvanceResult::NO_ACTIVE_SESSION;
    }
    if (node_code == current_node_code_) {
        return NavigationAdvanceResult::DUPLICATE_NODE;
    }

    for (size_t index = current_step_index_;
         index < session_.steps.size(); ++index) {
        const NavigationStep& step = session_.steps[index];
        if (step.to_node_code != node_code) continue;
        if (index > current_step_index_) {
            return NavigationAdvanceResult::UNKNOWN_NODE;
        }

        current_node_code_ = node_code;
        if (current_step_index_ + 1 >= session_.steps.size()) {
            state_ = NavigationState::ARRIVED;
            return NavigationAdvanceResult::ARRIVED;
        }
        ++current_step_index_;
        return NavigationAdvanceResult::STEP_ADVANCED;
    }
    return NavigationAdvanceResult::UNKNOWN_NODE;
}

NavigationAdvanceResult NavigationManager::observe_nfc(
    const String& nfc_uid) {
    if (state_ != NavigationState::NAVIGATING) {
        return NavigationAdvanceResult::NO_ACTIVE_SESSION;
    }
    for (size_t index = current_step_index_;
         index < session_.steps.size(); ++index) {
        const NavigationStep& step = session_.steps[index];
        if (step.arrival_nfc_uid.isEmpty() ||
            !step.arrival_nfc_uid.equalsIgnoreCase(nfc_uid)) {
            continue;
        }
        return observe_node(step.to_node_code);
    }
    return NavigationAdvanceResult::UNKNOWN_NODE;
}

NavigationState NavigationManager::state() const {
    return state_;
}

const NavigationSession& NavigationManager::session() const {
    return session_;
}

const NavigationStep* NavigationManager::current_step() const {
    if (current_step_index_ >= session_.steps.size()) return nullptr;
    return &session_.steps[current_step_index_];
}

size_t NavigationManager::current_step_index() const {
    return current_step_index_;
}

const String& NavigationManager::current_node_code() const {
    return current_node_code_;
}

const String& NavigationManager::last_nfc_uid() const {
    return last_nfc_uid_;
}

void NavigationManager::set_last_nfc_uid(const String& uid) {
    last_nfc_uid_ = uid;
}
