/**************************************************************************/
/*  editor_undo_redo_manager.cpp                                          */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,     */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE       */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "editor_undo_redo_manager.h"

#include "core/os/os.h"
#include "core/resource.h"
#include "editor/editor_data.h"
#include "editor/editor_log.h"
#include "editor/editor_node.h"
#include "scene/main/node.h"

EditorUndoRedoManager::History &EditorUndoRedoManager::get_or_create_history(int p_idx) {
	if (!history_map.has(p_idx)) {
		History history;
		history.id = p_idx;
		history.undo_redo = memnew(UndoRedo);
		history.saved_version = history.undo_redo->get_version();
		history.undo_redo->connect("version_changed", this, "_on_history_version_changed");
		history.undo_redo->set_commit_notify_callback(commit_notify_callback, commit_notify_userdata);
		history.undo_redo->set_method_notify_callback(method_notify_callback, method_notify_userdata);
		history.undo_redo->set_property_notify_callback(property_notify_callback, property_notify_userdata);
		history_map[p_idx] = history;
	}
	return history_map[p_idx];
}

UndoRedo *EditorUndoRedoManager::get_history_undo_redo(int p_idx) const {
	ERR_FAIL_COND_V(!history_map.has(p_idx), nullptr);
	return history_map[p_idx].undo_redo;
}

int EditorUndoRedoManager::_get_current_scene_history_id() const {
	if (!editor_data) {
		return INVALID_HISTORY;
	}
	return editor_data->get_current_edited_scene_history_id();
}

int EditorUndoRedoManager::get_history_id_for_object(Object *p_object) const {
	int history_id = INVALID_HISTORY;

	if (Node *node = Object::cast_to<Node>(p_object)) {
		Node *edited_scene = editor_data ? editor_data->get_edited_scene_root() : nullptr;
		if (edited_scene && (node == edited_scene || edited_scene->is_a_parent_of(node))) {
			const int current_history_id = _get_current_scene_history_id();
			if (current_history_id > 0) {
				history_id = current_history_id;
			}
		}
	}

	if (Resource *resource = Object::cast_to<Resource>(p_object)) {
		if (resource->is_built_in()) {
			if (resource->get_path() == String()) {
				const int current_history_id = _get_current_scene_history_id();
				if (current_history_id > 0) {
					history_id = current_history_id;
				}
			} else if (editor_data) {
				const String scene_path = resource->get_path().get_slice("::", 0);
				const int resource_history_id = editor_data->get_scene_history_id_from_path(scene_path);
				if (resource_history_id > 0) {
					history_id = resource_history_id;
				}
			}
		}
	}

	if (history_id == INVALID_HISTORY) {
		history_id = pending_action.history_id != INVALID_HISTORY ? pending_action.history_id : GLOBAL_HISTORY;
	}
	return history_id;
}

EditorUndoRedoManager::History &EditorUndoRedoManager::get_history_for_object(Object *p_object) {
	const int history_id = get_history_id_for_object(p_object);
	if (pending_action.history_id != INVALID_HISTORY && history_id != pending_action.history_id) {
		ERR_PRINT(vformat("UndoRedo history mismatch: expected %d, got %d.", pending_action.history_id, history_id));
		return get_or_create_history(pending_action.history_id);
	}

	History &history = get_or_create_history(history_id);
	if (pending_action.history_id == INVALID_HISTORY) {
		pending_action.history_id = history_id;
		history.undo_redo->create_action(pending_action.action_name, pending_action.merge_mode);
		pending_action_level = 1;
	}
	return history;
}

void EditorUndoRedoManager::create_action_for_history(const String &p_name, int p_history_id, UndoRedo::MergeMode p_mode) {
	if (pending_action.history_id != INVALID_HISTORY) {
		p_history_id = pending_action.history_id;
	} else {
		pending_action.action_name = p_name;
		pending_action.timestamp = OS::get_singleton()->get_ticks_usec();
		pending_action.merge_mode = p_mode;
	}

	if (p_history_id != INVALID_HISTORY) {
		pending_action.history_id = p_history_id;
		History &history = get_or_create_history(p_history_id);
		history.undo_redo->create_action(pending_action.action_name, pending_action.merge_mode);
		pending_action_level++;
	}
}

void EditorUndoRedoManager::create_action(const String &p_name, UndoRedo::MergeMode p_mode, Object *p_custom_context) {
	create_action_for_history(p_name, INVALID_HISTORY, p_mode);
	if (p_custom_context) {
		get_history_for_object(p_custom_context);
	}
}

void EditorUndoRedoManager::add_do_methodp(Object *p_object, const String &p_method, const Variant **p_args, int p_argcount) {
	ERR_FAIL_NULL(p_object);
	Variant args[VARIANT_ARG_MAX];
	for (int i = 0; i < VARIANT_ARG_MAX; i++) {
		args[i] = i < p_argcount ? *p_args[i] : Variant();
	}
	get_history_for_object(p_object).undo_redo->add_do_method(p_object, p_method,
			args[0], args[1], args[2], args[3], args[4], args[5], args[6], args[7]);
}

void EditorUndoRedoManager::add_undo_methodp(Object *p_object, const String &p_method, const Variant **p_args, int p_argcount) {
	ERR_FAIL_NULL(p_object);
	Variant args[VARIANT_ARG_MAX];
	for (int i = 0; i < VARIANT_ARG_MAX; i++) {
		args[i] = i < p_argcount ? *p_args[i] : Variant();
	}
	get_history_for_object(p_object).undo_redo->add_undo_method(p_object, p_method,
			args[0], args[1], args[2], args[3], args[4], args[5], args[6], args[7]);
}

Variant EditorUndoRedoManager::_add_do_method(const Variant **p_args, int p_argcount, Variant::CallError &r_error) {
	if (p_argcount < 2) {
		r_error.error = Variant::CallError::CALL_ERROR_TOO_FEW_ARGUMENTS;
		r_error.argument = 0;
		return Variant();
	}
	if (p_args[0]->get_type() != Variant::OBJECT) {
		r_error.error = Variant::CallError::CALL_ERROR_INVALID_ARGUMENT;
		r_error.argument = 0;
		r_error.expected = Variant::OBJECT;
		return Variant();
	}
	if (p_args[1]->get_type() != Variant::STRING) {
		r_error.error = Variant::CallError::CALL_ERROR_INVALID_ARGUMENT;
		r_error.argument = 1;
		r_error.expected = Variant::STRING;
		return Variant();
	}

	r_error.error = Variant::CallError::CALL_OK;
	Object *object = *p_args[0];
	String method = *p_args[1];
	add_do_methodp(object, method, p_args + 2, p_argcount - 2);
	return Variant();
}

Variant EditorUndoRedoManager::_add_undo_method(const Variant **p_args, int p_argcount, Variant::CallError &r_error) {
	if (p_argcount < 2) {
		r_error.error = Variant::CallError::CALL_ERROR_TOO_FEW_ARGUMENTS;
		r_error.argument = 0;
		return Variant();
	}
	if (p_args[0]->get_type() != Variant::OBJECT) {
		r_error.error = Variant::CallError::CALL_ERROR_INVALID_ARGUMENT;
		r_error.argument = 0;
		r_error.expected = Variant::OBJECT;
		return Variant();
	}
	if (p_args[1]->get_type() != Variant::STRING) {
		r_error.error = Variant::CallError::CALL_ERROR_INVALID_ARGUMENT;
		r_error.argument = 1;
		r_error.expected = Variant::STRING;
		return Variant();
	}

	r_error.error = Variant::CallError::CALL_OK;
	Object *object = *p_args[0];
	String method = *p_args[1];
	add_undo_methodp(object, method, p_args + 2, p_argcount - 2);
	return Variant();
}

void EditorUndoRedoManager::add_do_method(Object *p_object, const String &p_method, VARIANT_ARG_DECLARE) {
	VARIANT_ARGPTRS
	add_do_methodp(p_object, p_method, argptr, VARIANT_ARG_MAX);
}

void EditorUndoRedoManager::add_undo_method(Object *p_object, const String &p_method, VARIANT_ARG_DECLARE) {
	VARIANT_ARGPTRS
	add_undo_methodp(p_object, p_method, argptr, VARIANT_ARG_MAX);
}

void EditorUndoRedoManager::add_do_property(Object *p_object, const String &p_property, const Variant &p_value) {
	get_history_for_object(p_object).undo_redo->add_do_property(p_object, p_property, p_value);
}

void EditorUndoRedoManager::add_undo_property(Object *p_object, const String &p_property, const Variant &p_value) {
	get_history_for_object(p_object).undo_redo->add_undo_property(p_object, p_property, p_value);
}

void EditorUndoRedoManager::add_do_reference(Object *p_object) {
	get_history_for_object(p_object).undo_redo->add_do_reference(p_object);
}

void EditorUndoRedoManager::add_undo_reference(Object *p_object) {
	get_history_for_object(p_object).undo_redo->add_undo_reference(p_object);
}

void EditorUndoRedoManager::commit_action(bool p_execute) {
	if (pending_action.history_id == INVALID_HISTORY || pending_action_level <= 0) {
		pending_action = Action();
		pending_action_level = 0;
		return;
	}

	is_committing = true;
	History &history = get_or_create_history(pending_action.history_id);
	history.undo_redo->commit_action(p_execute);
	pending_action_level--;

	if (pending_action_level > 0) {
		is_committing = false;
		return;
	}

	history.redo_stack.clear();
	bool merged = false;
	if (!history.undo_stack.empty()) {
		switch (pending_action.merge_mode) {
			case UndoRedo::MERGE_DISABLE:
				break;
			case UndoRedo::MERGE_ENDS: {
				if (history.undo_stack.size() >= 2) {
					const Action &previous = history.undo_stack.back()->get();
					const Action &before_previous = history.undo_stack.back()->prev()->get();
					merged = previous.merge_mode == pending_action.merge_mode &&
							before_previous.merge_mode == pending_action.merge_mode &&
							previous.action_name == pending_action.action_name &&
							before_previous.action_name == pending_action.action_name;
				}
			} break;
			case UndoRedo::MERGE_ALL: {
				const Action &previous = history.undo_stack.back()->get();
				merged = previous.merge_mode == pending_action.merge_mode &&
						previous.action_name == pending_action.action_name;
			} break;
		}
	}

	if (!merged) {
		history.undo_stack.push_back(pending_action);
	}
	pending_action = Action();
	pending_action_level = 0;
	is_committing = false;
	emit_signal("history_changed");
}

bool EditorUndoRedoManager::is_committing_action() const {
	return is_committing;
}

EditorUndoRedoManager::History *EditorUndoRedoManager::_get_newest_undo() {
	History *selected_history = nullptr;
	uint64_t newest_timestamp = 0;
	const int current_scene_history_id = _get_current_scene_history_id();

	for (Map<int, History>::Element *E = history_map.front(); E; E = E->next()) {
		const int id = E->key();
		if (id != GLOBAL_HISTORY && id != current_scene_history_id) {
			continue;
		}
		History &history = E->get();
		if (!history.undo_stack.empty() && (!selected_history || history.undo_stack.back()->get().timestamp >= newest_timestamp)) {
			selected_history = &history;
			newest_timestamp = history.undo_stack.back()->get().timestamp;
		}
	}
	return selected_history;
}

bool EditorUndoRedoManager::undo() {
	History *history = _get_newest_undo();
	return history ? undo_history(history->id) : false;
}

bool EditorUndoRedoManager::undo_history(int p_id) {
	ERR_FAIL_COND_V(p_id == INVALID_HISTORY, false);
	History &history = get_or_create_history(p_id);
	ERR_FAIL_COND_V(history.undo_stack.empty(), false);
	Action action = history.undo_stack.back()->get();
	history.undo_stack.pop_back();
	history.redo_stack.push_back(action);
	return history.undo_redo->undo();
}

bool EditorUndoRedoManager::redo() {
	History *selected_history = nullptr;
	uint64_t oldest_timestamp = UINT64_MAX;
	const int current_scene_history_id = _get_current_scene_history_id();

	for (Map<int, History>::Element *E = history_map.front(); E; E = E->next()) {
		const int id = E->key();
		if (id != GLOBAL_HISTORY && id != current_scene_history_id) {
			continue;
		}
		History &history = E->get();
		if (!history.redo_stack.empty() && (!selected_history || history.redo_stack.back()->get().timestamp <= oldest_timestamp)) {
			selected_history = &history;
			oldest_timestamp = history.redo_stack.back()->get().timestamp;
		}
	}
	return selected_history ? redo_history(selected_history->id) : false;
}

bool EditorUndoRedoManager::redo_history(int p_id) {
	ERR_FAIL_COND_V(p_id == INVALID_HISTORY, false);
	History &history = get_or_create_history(p_id);
	ERR_FAIL_COND_V(history.redo_stack.empty(), false);
	Action action = history.redo_stack.back()->get();
	history.redo_stack.pop_back();
	history.undo_stack.push_back(action);
	return history.undo_redo->redo();
}

void EditorUndoRedoManager::clear_history(bool p_increase_version, int p_idx) {
	if (p_idx != INVALID_HISTORY) {
		History &history = get_or_create_history(p_idx);
		history.undo_redo->clear_history(p_increase_version);
		history.undo_stack.clear();
		history.redo_stack.clear();
		if (!p_increase_version) {
			set_history_as_saved(p_idx);
		}
		emit_signal("history_changed");
		return;
	}

	for (Map<int, History>::Element *E = history_map.front(); E; E = E->next()) {
		E->get().undo_redo->clear_history(p_increase_version);
		set_history_as_saved(E->key());
		E->get().undo_stack.clear();
		E->get().redo_stack.clear();
	}
	emit_signal("history_changed");
}

void EditorUndoRedoManager::set_history_as_saved(int p_idx) {
	History &history = get_or_create_history(p_idx);
	history.saved_version = history.undo_redo->get_version();
}

void EditorUndoRedoManager::set_history_as_unsaved(int p_idx) {
	History &history = get_or_create_history(p_idx);
	history.saved_version = (uint64_t)-1;
}

bool EditorUndoRedoManager::is_history_unsaved(int p_idx) {
	History &history = get_or_create_history(p_idx);
	return history.undo_redo->get_version() != history.saved_version;
}

bool EditorUndoRedoManager::has_undo() {
	const int current_scene_history_id = _get_current_scene_history_id();
	for (Map<int, History>::Element *E = history_map.front(); E; E = E->next()) {
		if ((E->key() == GLOBAL_HISTORY || E->key() == current_scene_history_id) && !E->get().undo_stack.empty()) {
			return true;
		}
	}
	return false;
}

bool EditorUndoRedoManager::has_redo() {
	const int current_scene_history_id = _get_current_scene_history_id();
	for (Map<int, History>::Element *E = history_map.front(); E; E = E->next()) {
		if ((E->key() == GLOBAL_HISTORY || E->key() == current_scene_history_id) && !E->get().redo_stack.empty()) {
			return true;
		}
	}
	return false;
}

String EditorUndoRedoManager::get_current_action_name() {
	History *history = _get_newest_undo();
	return history ? history->undo_redo->get_current_action_name() : String();
}

int EditorUndoRedoManager::get_current_action_history_id() {
	History *history = _get_newest_undo();
	return history ? history->id : INVALID_HISTORY;
}

uint64_t EditorUndoRedoManager::get_version() {
	const int history_id = _get_current_scene_history_id();
	return get_or_create_history(history_id > 0 ? history_id : GLOBAL_HISTORY).undo_redo->get_version();
}

void EditorUndoRedoManager::discard_history(int p_idx) {
	if (!history_map.has(p_idx)) {
		return;
	}
	memdelete(history_map[p_idx].undo_redo);
	history_map.erase(p_idx);
}

void EditorUndoRedoManager::set_commit_notify_callback(UndoRedo::CommitNotifyCallback p_callback, void *p_userdata) {
	commit_notify_callback = p_callback;
	commit_notify_userdata = p_userdata;
	for (Map<int, History>::Element *E = history_map.front(); E; E = E->next()) {
		E->get().undo_redo->set_commit_notify_callback(p_callback, p_userdata);
	}
}

void EditorUndoRedoManager::set_method_notify_callback(UndoRedo::MethodNotifyCallback p_callback, void *p_userdata) {
	method_notify_callback = p_callback;
	method_notify_userdata = p_userdata;
	for (Map<int, History>::Element *E = history_map.front(); E; E = E->next()) {
		E->get().undo_redo->set_method_notify_callback(p_callback, p_userdata);
	}
}

void EditorUndoRedoManager::set_property_notify_callback(UndoRedo::PropertyNotifyCallback p_callback, void *p_userdata) {
	property_notify_callback = p_callback;
	property_notify_userdata = p_userdata;
	for (Map<int, History>::Element *E = history_map.front(); E; E = E->next()) {
		E->get().undo_redo->set_property_notify_callback(p_callback, p_userdata);
	}
}

void EditorUndoRedoManager::_on_history_version_changed() {
	emit_signal("version_changed");
}

void EditorUndoRedoManager::_bind_methods() {
	ClassDB::bind_method(D_METHOD("create_action", "name", "merge_mode", "custom_context"), &EditorUndoRedoManager::create_action, DEFVAL(""), DEFVAL(UndoRedo::MERGE_DISABLE), DEFVAL((Object *)nullptr));
	ClassDB::bind_method(D_METHOD("commit_action", "execute"), &EditorUndoRedoManager::commit_action, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("is_committing_action"), &EditorUndoRedoManager::is_committing_action);

	MethodInfo do_method_info;
	do_method_info.name = "add_do_method";
	do_method_info.arguments.push_back(PropertyInfo(Variant::OBJECT, "object"));
	do_method_info.arguments.push_back(PropertyInfo(Variant::STRING, "method"));
	ClassDB::bind_vararg_method(METHOD_FLAGS_DEFAULT, "add_do_method", &EditorUndoRedoManager::_add_do_method, do_method_info, varray(), false);

	MethodInfo undo_method_info;
	undo_method_info.name = "add_undo_method";
	undo_method_info.arguments.push_back(PropertyInfo(Variant::OBJECT, "object"));
	undo_method_info.arguments.push_back(PropertyInfo(Variant::STRING, "method"));
	ClassDB::bind_vararg_method(METHOD_FLAGS_DEFAULT, "add_undo_method", &EditorUndoRedoManager::_add_undo_method, undo_method_info, varray(), false);

	ClassDB::bind_method(D_METHOD("add_do_property", "object", "property", "value"), &EditorUndoRedoManager::add_do_property);
	ClassDB::bind_method(D_METHOD("add_undo_property", "object", "property", "value"), &EditorUndoRedoManager::add_undo_property);
	ClassDB::bind_method(D_METHOD("add_do_reference", "object"), &EditorUndoRedoManager::add_do_reference);
	ClassDB::bind_method(D_METHOD("add_undo_reference", "object"), &EditorUndoRedoManager::add_undo_reference);
	ClassDB::bind_method(D_METHOD("get_object_history_id", "object"), &EditorUndoRedoManager::get_history_id_for_object);
	ClassDB::bind_method(D_METHOD("get_history_undo_redo", "history_id"), &EditorUndoRedoManager::get_history_undo_redo);
	ClassDB::bind_method(D_METHOD("undo"), &EditorUndoRedoManager::undo);
	ClassDB::bind_method(D_METHOD("undo_history", "history_id"), &EditorUndoRedoManager::undo_history);
	ClassDB::bind_method(D_METHOD("redo"), &EditorUndoRedoManager::redo);
	ClassDB::bind_method(D_METHOD("redo_history", "history_id"), &EditorUndoRedoManager::redo_history);
	ClassDB::bind_method(D_METHOD("clear_history", "increase_version", "history_id"), &EditorUndoRedoManager::clear_history, DEFVAL(true), DEFVAL(INVALID_HISTORY));
	ClassDB::bind_method(D_METHOD("has_undo"), &EditorUndoRedoManager::has_undo);
	ClassDB::bind_method(D_METHOD("has_redo"), &EditorUndoRedoManager::has_redo);
	ClassDB::bind_method(D_METHOD("get_current_action_name"), &EditorUndoRedoManager::get_current_action_name);
	ClassDB::bind_method(D_METHOD("get_version"), &EditorUndoRedoManager::get_version);

	ADD_SIGNAL(MethodInfo("history_changed"));
	ADD_SIGNAL(MethodInfo("version_changed"));

	BIND_ENUM_CONSTANT(GLOBAL_HISTORY);
	BIND_ENUM_CONSTANT(INVALID_HISTORY);
}

EditorUndoRedoManager::EditorUndoRedoManager(EditorData *p_editor_data) {
	editor_data = p_editor_data;
}

EditorUndoRedoManager::~EditorUndoRedoManager() {
	while (history_map.size()) {
		discard_history(history_map.front()->key());
	}
}
