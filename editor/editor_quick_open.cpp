/**************************************************************************/
/*  editor_quick_open.cpp                                                 */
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
/* without limitation the rights to use, copy, modify, merge, publish,    */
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
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "editor_quick_open.h"
#include "core/io/image_loader.h"
#include "core/io/resource_loader.h"
#include "editor/audio_stream_preview.h"
#include "editor_node.h"
#include "scene/gui/center_container.h"
#include "scene/gui/check_box.h"

#include "core/os/keyboard.h"

void EditorQuickOpen::popup_dialog(const StringName &p_base, bool p_enable_multi, bool p_dontclear, bool p_exact_type_match) {
	base_type = p_base;
	exact_type_match = p_exact_type_match;
	img_preview->set_visible(base_type == "Texture");
	waveform_preview->set_visible(_is_audio_filter());
	audio_controls->set_visible(_is_audio_filter());

	search_options->set_select_mode(p_enable_multi ? Tree::SELECT_MULTI : Tree::SELECT_SINGLE);
	popup_centered_ratio(0.4);

	if (p_dontclear) {
		search_box->select_all();
	} else {
		search_box->clear();
	}

	search_box->grab_focus();
	_update_search();
}

bool EditorQuickOpen::_is_audio_filter() const {
	if (exact_type_match) {
		return false;
	}

	Vector<String> base_types = String(base_type).split(",", false);
	for (int i = 0; i < base_types.size(); i++) {
		if (EditorNode::get_editor_data().class_equals_or_inherits(base_types[i], "AudioStream")) {
			return true;
		}
	}
	return false;
}

String EditorQuickOpen::get_selected() const {
	TreeItem *ti = search_options->get_selected();
	if (!ti) {
		return String();
	}

	return "res://" + ti->get_text(0);
}

Vector<String> EditorQuickOpen::get_selected_files() const {
	Vector<String> files;

	TreeItem *item = search_options->get_next_selected(search_options->get_root());
	while (item) {
		files.push_back("res://" + item->get_text(0));

		item = search_options->get_next_selected(item);
	}

	return files;
}

void EditorQuickOpen::_text_changed(const String &p_newtext) {
	_update_search();
}

void EditorQuickOpen::_sbox_input(const Ref<InputEvent> &p_ie) {
	Ref<InputEventKey> k = p_ie;
	if (k.is_valid()) {
		switch (k->get_scancode()) {
			case KEY_UP:
			case KEY_DOWN:
			case KEY_PAGEUP:
			case KEY_PAGEDOWN: {
				search_options->call("_gui_input", k);
				search_box->accept_event();

				TreeItem *root = search_options->get_root();
				if (!root->get_children()) {
					break;
				}

				TreeItem *current = search_options->get_selected();

				TreeItem *item = search_options->get_next_selected(root);
				while (item) {
					item->deselect(0);
					item = search_options->get_next_selected(item);
				}

				current->select(0);
			} break;
		}
	}
}

float EditorQuickOpen::_path_cmp(String search, String path) const {
	// Exact match.
	if (search == path) {
		return 1.2f;
	}

	// Substring match, with positive bias for matches close to the end of the path.
	int pos = path.rfindn(search);
	if (pos != -1) {
		return 1.1f + 0.09 / (path.length() - pos + 1);
	}

	// Similarity.
	return path.to_lower().similarity(search.to_lower());
}

void EditorQuickOpen::_parse_fs(EditorFileSystemDirectory *efsd, Vector<Pair<String, Ref<Texture>>> &list) {
	for (int i = 0; i < efsd->get_subdir_count(); i++) {
		_parse_fs(efsd->get_subdir(i), list);
	}

	Vector<String> search_array = search_box->get_text().split(" ",false);
	//String search_text = search_box->get_text().split;

	Vector<String> base_types = String(base_type).split(String(","),false);
	for (int i = 0; i < efsd->get_file_count(); i++) {
		String file = efsd->get_file_path(i);
		file = file.substr(6, file.length());
		if (!include_addons->is_pressed()) {
			String addons_path = ProjectSettings::get_singleton()->get("application/config/addons");
			addons_path = addons_path.trim_prefix("res://");
			if (file.find(addons_path, 0) != -1) {
				continue;
			}
		}

		StringName file_type = efsd->get_file_type(i);
		// Iterate all possible base types.
		for (int j = 0; j < base_types.size(); j++) {

			// TODO: this is a bit slow to run, but i can't find any other way to do it.
			bool valid = exact_type_match ? file_type == base_types[j] : EditorNode::get_editor_data().class_equals_or_inherits(file_type, base_types[j]);
			if (exact_type_match && file_type == "Resource" && ResourceLoader::get_resource_type(efsd->get_file_path(i)) == "Resource") {
				RES resource = ResourceLoader::load(efsd->get_file_path(i));
				if (resource.is_null()) {
					valid = false;
				} else if (resource->get_script_class_name() != StringName()) {
					valid = base_types.find(resource->get_script_class_name()) != -1;
				} else {
					valid = base_types[j] == "Resource";
				}
			} else if (!exact_type_match && !valid) {
				if (!ClassDB::class_exists(base_types[j]) && ResourceLoader::get_resource_type(efsd->get_file_path(i)) == "Resource") {
					auto res = ResourceLoader::load(efsd->get_file_path(i));
					valid = res.is_valid() && res->get_script_class_name() == base_types[j];
				}
			}
			if (valid) { // && search_text.is_subsequence_ofi(file)
				bool within_search = true;
				for (int t = 0; t < search_array.size(); t++) {
					if (!search_array[t].is_subsequence_ofi(file)) {
						within_search = false;
					}
				}
				if (!within_search) {
					continue;
				}
				Pair<String, Ref<Texture>> pair;
				pair.first = file;
				StringName icon_name = search_options->has_icon(file_type, ei) ? file_type : ot;
				pair.second = search_options->get_icon(icon_name, ei);
				if (ImageLoader::recognize(file.get_extension())) {
					uint64_t modified_time = efsd->get_file_modified_time(i);
					if (image_icon_cache.has(file) && image_icon_cache[file].first == modified_time) {
						if (image_icon_cache[file].second.is_valid()) {
							pair.second = image_icon_cache[file].second;
						}
					} else {
						Pair<uint64_t, Ref<Texture>> cached_icon;
						cached_icon.first = modified_time;
						Ref<Image> iconimage = memnew(Image);
						Error err = ImageLoader::load_image(efsd->get_file_path(i), iconimage, nullptr, true);
						if (err == OK) {
							Ref<ImageTexture> icontexture = memnew(ImageTexture);
							icontexture->create_from_image(iconimage, 0);
							icontexture->set_size_override(Size2(24, 24));
							cached_icon.second = icontexture;
							pair.second = icontexture;
						}
						image_icon_cache[file] = cached_icon;
					}
				}
				// Create pair
				list.push_back(pair);

				// Stop testing base types as soon as we got a match.
				break;
			}
		}
	}
}

Vector<Pair<String, Ref<Texture>>> EditorQuickOpen::_sort_fs(Vector<Pair<String, Ref<Texture>>> &list) {
	String search_text = search_box->get_text();
	Vector<Pair<String, Ref<Texture>>> sorted_list;

	if (search_text == String() || list.size() == 0) {
		return list;
	}

	Vector<float> scores;
	scores.resize(list.size());
	for (int i = 0; i < list.size(); i++) {
		scores.write[i] = _path_cmp(search_text, list[i].first);
	}

	while (list.size() > 0) {
		float best_score = 0.0f;
		int best_idx = 0;

		for (int i = 0; i < list.size(); i++) {
			float current_score = scores[i];
			if (current_score > best_score) {
				best_score = current_score;
				best_idx = i;
			}
		}

		sorted_list.push_back(list[best_idx]);
		list.remove(best_idx);
		scores.remove(best_idx);
	}

	return sorted_list;
}

void EditorQuickOpen::_update_search() {
	search_options->clear();
	TreeItem *root = search_options->create_item();
	EditorFileSystemDirectory *efsd = EditorFileSystem::get_singleton()->get_filesystem();
	Vector<Pair<String, Ref<Texture>>> list;

	_stop_audio();
	audio_stream.unref();
	audio_player->set_stream(Ref<AudioStream>());
	play_button->set_disabled(true);
	stop_button->set_disabled(true);
	img_preview->set_texture(Ref<Texture>());
	img_preview->update();
	waveform_preview->update();

	_parse_fs(efsd, list);
	list = _sort_fs(list);

	for (int i = 0; i < list.size(); i++) {
		TreeItem *ti = search_options->create_item(root);
		ti->set_text(0, list[i].first);
		ti->set_icon(0, list[i].second);
	}

	if (root->get_children()) {
		TreeItem *ti = root->get_children();

		ti->select(0);
		ti->set_as_cursor(0);
	}

	get_ok()->set_disabled(root->get_children() == nullptr);
	_selected();
}

void EditorQuickOpen::_selected_multi(TreeItem *p_current, int p_column = 0, bool p_selected = true) {
	_selected();
}

void EditorQuickOpen::_selected() {
	TreeItem *ti = search_options->get_selected();
	if (!ti) {
		_stop_audio();
		audio_stream.unref();
		audio_player->set_stream(Ref<AudioStream>());
		play_button->set_disabled(true);
		stop_button->set_disabled(true);
		img_preview->set_texture(Ref<Texture>());
		waveform_preview->update();
		return;
	}

	if (_is_audio_filter()) {
		_stop_audio();
		img_preview->set_texture(Ref<Texture>());
		RES resource = ResourceLoader::load("res://" + ti->get_text(0));
		AudioStream *stream = Object::cast_to<AudioStream>(resource.ptr());
		audio_stream = stream ? Ref<AudioStream>(stream) : Ref<AudioStream>();
		audio_player->set_stream(audio_stream);
		play_button->set_disabled(audio_stream.is_null());
		stop_button->set_disabled(audio_stream.is_null());
		waveform_preview->update();
		return;
	}

	_stop_audio();
	audio_stream.unref();
	audio_player->set_stream(Ref<AudioStream>());
	play_button->set_disabled(true);
	stop_button->set_disabled(true);
	img_preview->set_texture(ti->get_icon(0));
	img_preview->update();
}

void EditorQuickOpen::_draw_audio_preview() {
	if (audio_stream.is_null()) {
		return;
	}

	AudioStreamPreviewGenerator *preview_generator = AudioStreamPreviewGenerator::get_singleton();
	if (!preview_generator) {
		return;
	}
	Ref<AudioStreamPreview> preview = preview_generator->generate_preview(audio_stream);
	if (preview.is_null() || preview->get_length() <= 0) {
		return;
	}

	Size2 size = waveform_preview->get_size();
	int width = int(size.width);
	if (width <= 0 || size.height <= 0) {
		return;
	}

	float preview_length = preview->get_length();
	Color color = get_color("contrast_color_2", "Editor");
	for (int x = 0; x < width; x++) {
		float time_from = x * preview_length / width;
		float time_to = (x + 1) * preview_length / width;
		float max = preview->get_max(time_from, time_to) * 0.5 + 0.5;
		float min = preview->get_min(time_from, time_to) * 0.5 + 0.5;
		waveform_preview->draw_line(Point2(x, min * size.height), Point2(x, max * size.height), color);
	}
}

void EditorQuickOpen::_play_audio() {
	if (audio_player->is_playing()) {
		_stop_audio();
	} else if (audio_stream.is_valid()) {
		audio_player->set_stream(audio_stream);
		audio_player->play();
		play_button->set_icon(get_icon("Pause", "EditorIcons"));
	}
}

void EditorQuickOpen::_stop_audio() {
	if (audio_player) {
		audio_player->stop();
	}
	if (play_button) {
		play_button->set_icon(get_icon("MainPlay", "EditorIcons"));
	}
}

void EditorQuickOpen::_audio_finished() {
	play_button->set_icon(get_icon("MainPlay", "EditorIcons"));
}

void EditorQuickOpen::_preview_changed(ObjectID p_id) {
	if (audio_stream.is_valid() && audio_stream->get_instance_id() == p_id) {
		waveform_preview->update();
	}
}

void EditorQuickOpen::_confirmed() {
	TreeItem *ti = search_options->get_selected();
	if (!ti) {
		return;
	}
	emit_signal("quick_open");
	_stop_audio();
	hide();
}


void EditorQuickOpen::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_ENTER_TREE: {
			connect("confirmed", this, "_confirmed");

			search_box->set_clear_button_enabled(true);
			FALLTHROUGH;
		}
		case NOTIFICATION_THEME_CHANGED: {
			search_box->set_right_icon(get_icon("Search", "EditorIcons"));
			waveform_preview->set_frame_color(get_color("dark_color_2", "Editor"));
			play_button->set_icon(get_icon("MainPlay", "EditorIcons"));
			stop_button->set_icon(get_icon("Stop", "EditorIcons"));
		} break;
		case NOTIFICATION_READY: {
			AudioStreamPreviewGenerator *preview_generator = AudioStreamPreviewGenerator::get_singleton();
			if (preview_generator && !preview_generator->is_connected("preview_updated", this, "_preview_changed")) {
				preview_generator->connect("preview_updated", this, "_preview_changed");
			}
		} break;
		case NOTIFICATION_VISIBILITY_CHANGED: {
			if (!is_visible_in_tree()) {
				_stop_audio();
				image_icon_cache.clear();
			}
		} break;
		case NOTIFICATION_EXIT_TREE: {
			disconnect("confirmed", this, "_confirmed");
		} break;
	}
}

StringName EditorQuickOpen::get_base_type() const {
	return base_type;
}

void EditorQuickOpen::_bind_methods() {
	ClassDB::bind_method(D_METHOD("_text_changed"), &EditorQuickOpen::_text_changed);
	ClassDB::bind_method(D_METHOD("_selected"), &EditorQuickOpen::_selected);
	ClassDB::bind_method(D_METHOD("_draw_audio_preview"), &EditorQuickOpen::_draw_audio_preview);
	ClassDB::bind_method(D_METHOD("_play_audio"), &EditorQuickOpen::_play_audio);
	ClassDB::bind_method(D_METHOD("_stop_audio"), &EditorQuickOpen::_stop_audio);
	ClassDB::bind_method(D_METHOD("_audio_finished"), &EditorQuickOpen::_audio_finished);
	ClassDB::bind_method(D_METHOD("_preview_changed"), &EditorQuickOpen::_preview_changed);
	//ClassDB::bind_method(D_METHOD("_selected_multi", "item", "column", "selected"), &EditorQuickOpen::_selected_multi, DEFVAL(0), DEFVAL(true));
	ClassDB::bind_method(D_METHOD("_confirmed"), &EditorQuickOpen::_confirmed);
	ClassDB::bind_method(D_METHOD("_sbox_input"), &EditorQuickOpen::_sbox_input);
	ClassDB::bind_method(D_METHOD("_addons_toggled"), &EditorQuickOpen::_addons_toggled);

	ADD_SIGNAL(MethodInfo("quick_open"));
}

void EditorQuickOpen::_addons_toggled(bool) {
	_update_search();
}

EditorQuickOpen::EditorQuickOpen() {
	VBoxContainer *vbc = memnew(VBoxContainer);
	HBoxContainer *hbc = memnew(HBoxContainer);
	VBoxContainer *preview_vbox = memnew(VBoxContainer);
	add_child(vbc);

	HBoxContainer *hbc_margin = memnew(HBoxContainer);
	vbc->add_margin_child(TTR("Search:"), hbc_margin);

	search_box = memnew(LineEdit);
	search_box->set_h_size_flags(SIZE_EXPAND_FILL);
	search_box->connect("text_changed", this, "_text_changed");
	search_box->connect("gui_input", this, "_sbox_input");
	hbc_margin->add_child(search_box);

	include_addons = memnew(CheckBox);
	include_addons->set_text(TTR("Include addons"));
	include_addons->connect("toggled", this, "_addons_toggled");
	hbc_margin->add_child(include_addons);

	hbc->set_h_size_flags(SIZE_EXPAND_FILL);
	hbc->set_v_size_flags(SIZE_EXPAND_FILL);
	vbc->add_child(hbc);

	preview_vbox->set_h_size_flags(SIZE_FILL);
	hbc->add_child(preview_vbox);
	img_preview = memnew(TextureRect);
	img_preview->set_custom_minimum_size(Size2(128, 128));
	img_preview->set_stretch_mode(TextureRect::STRETCH_KEEP_ASPECT_CENTERED);
	img_preview->set_h_size_flags(SIZE_FILL);
	img_preview->set_v_size_flags(SIZE_FILL);
	preview_vbox->add_child(img_preview);

	waveform_preview = memnew(ColorRect);
	waveform_preview->set_custom_minimum_size(Size2(128, 100));
	waveform_preview->set_v_size_flags(SIZE_EXPAND_FILL);
	waveform_preview->connect("draw", this, "_draw_audio_preview");
	waveform_preview->hide();
	preview_vbox->add_child(waveform_preview);

	HBoxContainer *audio_controls_container = memnew(HBoxContainer);
	audio_controls_container->set_alignment(BoxContainer::ALIGN_CENTER);
	audio_controls_container->hide();
	preview_vbox->add_child(audio_controls_container);
	audio_controls = audio_controls_container;

	play_button = memnew(ToolButton);
	play_button->set_focus_mode(Control::FOCUS_NONE);
	play_button->set_disabled(true);
	play_button->connect("pressed", this, "_play_audio");
	audio_controls_container->add_child(play_button);

	stop_button = memnew(ToolButton);
	stop_button->set_focus_mode(Control::FOCUS_NONE);
	stop_button->set_disabled(true);
	stop_button->connect("pressed", this, "_stop_audio");
	audio_controls_container->add_child(stop_button);

	audio_player = memnew(AudioStreamPlayer);
	audio_player->connect("finished", this, "_audio_finished");
	add_child(audio_player);

	VBoxContainer *tree_vbox = memnew(VBoxContainer);
	tree_vbox->set_h_size_flags(SIZE_EXPAND_FILL);
	tree_vbox->set_v_size_flags(SIZE_EXPAND_FILL);
	hbc->add_child(tree_vbox);
	search_options = memnew(Tree);
	search_options->connect("item_activated", this, "_confirmed");
	//search_options->connect("multi_selected", this, "_selected_multi");
	search_options->connect("item_selected", this, "_selected");
	search_options->set_hide_root(true);
	search_options->set_hide_folding(true);
	search_options->add_constant_override("draw_guides", 1);
	tree_vbox->add_margin_child(TTR("Matches:"), search_options, true);

	get_ok()->set_text(TTR("Open"));
	get_ok()->set_disabled(true);
	register_text_enter(search_box);
	set_hide_on_ok(false);

	ei = "EditorIcons";
	ot = "Object";
}
