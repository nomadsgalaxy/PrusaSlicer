
// ---- item 141: the two U1s of the farm, with the community bundle ----
namespace {

struct U1SyncFixture : public ConnectSelectPrinterFixture
{
    U1SyncFixture()
    {
        const char* presets = std::getenv("U1_PRESETS");
        REQUIRE(presets != nullptr);
        auto paths = Slic3r::Biz::Preset::IO::BundlePaths::make_test_runtime(Tests::get_datadir());
        paths.app_bundle_path = presets;
        project_interactor->preset_interactor().load_preset_bundle(paths);
        std::ifstream list{std::getenv("U1_LIST")};
        printer_list = nlohmann::json::parse(list);
    }

    void pick(const nlohmann::json& id)
    {
        const std::string uuid = id.get<std::string>();
        select_from_connect(uuid, [&] { return physical_printers().selected_uuid() == uuid; });
        // A pick of the selected printer finishes at once, so let its late reply arrive here.
        const auto settled = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
        dispatch_until([&] { return std::chrono::steady_clock::now() > settled; });
        CHECK(errors.empty());
        CHECK(warnings.empty());
        CHECK(physical_printers().selected_uuid() == uuid);
    }

    std::string colors()
    {
        std::string out;
        const Slic3r::Domain::ConfigItem* item =
            selected_config_container().project_settings().items.find("extruder_colour");
        for (const auto& c : item->value().get<std::vector<std::string>>()) out += c + " ";
        return out;
    }

    std::string materials()
    {
        const auto& preset = project_interactor->preset_interactor().selected_printer_preset();
        std::string out;
        for (size_t i = 0; i < preset.materials.size(); ++i) {
            out += std::string{preset.materials[i].short_name()}
                + (material_match(i) == Slic3r::Biz::PhysicalPrinter::ConnectMatch::Match ? "[green] " : "[not green] ");
        }
        return out;
    }

    void report(const std::string& what)
    {
        const auto& preset = project_interactor->preset_interactor().selected_printer_preset();
        std::string on;
        for (size_t i = 0; i < preset.materials.size(); ++i) on += preset.is_extruder_enabled(i) ? "1" : "0";
        outp("U1SYNC ", what, " | print: ", std::string{preset.print.short_name()}, " | on: ", on,
             " | ", materials(), "| ", colors());
    }
};

} // namespace

TEST_CASE_METHOD(U1SyncFixture, "U1 heads follow the farm", "[.][U1Sync]")
{
    const nlohmann::json farm = printer_list;
    for (const auto& printer : farm["printers"]) {
        pick(printer["uuid"]);
        report("picked " + printer["name"].get<std::string>());
        const auto& preset = project_interactor->preset_interactor().selected_printer_preset();
        REQUIRE(preset.materials.size() == 4);
        for (size_t i = 0; i < 4; ++i) {
            const auto& mat = printer["tools"][std::to_string(i)]["material_package_instance"]["package"]["material"];
            CHECK(selected_filament_type(i) == mat["type"].get<std::string>());
            CHECK(material_match(i) == Slic3r::Biz::PhysicalPrinter::ConnectMatch::Match);
            if (std::getenv("U1_COLORS") != nullptr) {
                CHECK(colors().substr(i * 8, 7) == mat["primary_color"]["color_rgba"].get<std::string>().substr(0, 7));
            }
        }
    }
}

TEST_CASE_METHOD(U1SyncFixture, "A ready project keeps the colors of a U1", "[.][U1Sync]")
{
    const nlohmann::json farm = printer_list;
    const std::string out_dir = std::getenv("U1_OUT");
    for (const auto& printer : farm["printers"]) {
        project_interactor->new_project();
        pick(printer["uuid"]);
        std::vector<std::string> wanted;
        for (size_t i = 0; i < 4; ++i) {
            wanted.push_back(printer["tools"][std::to_string(i)]["material_package_instance"]["package"]["material"]
                                    ["primary_color"]["color_rgba"].get<std::string>().substr(0, 7));
        }
        project_interactor->project_settings_interactor().set_colors_from_connect(
            project_interactor->selected_project_id(), project_interactor->selected_config_container_id(), wanted);
        project_interactor->preset_interactor().set_enabled_extruders({true, true, true, true});
        report("prepared " + printer["name"].get<std::string>());
        const fs::path file = fs::path{out_dir} / (printer["name"].get<std::string>() + ".3mf");
        const auto saved = project_interactor->save_selected_project(file, {});
        REQUIRE(saved.has_value());

        const auto before = project_interactor->selected_project_id();
        project_interactor->load_project(file);
        dispatch_until([&] { return project_interactor->selected_project_id() != before; });
        REQUIRE(project_interactor->selected_project_id() != before);
        report("reopened " + printer["name"].get<std::string>());
        CHECK(colors() == wanted[0] + " " + wanted[1] + " " + wanted[2] + " " + wanted[3] + " ");
        pick(printer["uuid"]);
        report("picked again " + printer["name"].get<std::string>());
        CHECK(colors() == wanted[0] + " " + wanted[1] + " " + wanted[2] + " " + wanted[3] + " ");
    }
}

TEST_CASE_METHOD(U1SyncFixture, "Heads that are on when a U1 is picked", "[.][U1Sync]")
{
    const bool patched = std::getenv("U1_PATCHED") != nullptr;
    const std::vector<bool> all{true, true, true, true};
    const nlohmann::json farm = printer_list;
    const std::string first = farm["printers"][0]["uuid"].get<std::string>();
    const std::string second = farm["printers"][1]["uuid"].get<std::string>();
    auto& presets = project_interactor->preset_interactor();
    auto on = [&](size_t slot) { return presets.selected_printer_preset().is_extruder_enabled(slot); };

    report("before any pick");
    pick(first);
    report("first pick");
    CHECK(on(0));
    for (size_t slot = 1; slot < 4; ++slot) CHECK(on(slot) == patched);

    presets.set_enabled_extruders(all);
    pick(first);
    report("all on, same U1 again");
    for (size_t slot = 0; slot < 4; ++slot) CHECK(on(slot));
    pick(second);
    report("all on, other U1");
    for (size_t slot = 0; slot < 4; ++slot) CHECK(on(slot));

    presets.set_enabled_extruders({false, true, false, false});
    pick(first);
    report("only head 2 on, other U1");
    CHECK_FALSE(on(0));
    CHECK(on(1));
    CHECK_FALSE(on(2));

    project_interactor->new_project();
    report("new tab");
    CHECK(on(0));
    pick(first);
    report("new tab, picked");
    for (size_t slot = 1; slot < 4; ++slot) CHECK(on(slot) == patched);
}

// The starter project: a U1 with every head on, 0.20mm and no objects. U1_OUT/starter.3mf
TEST_CASE_METHOD(U1SyncFixture, "Make the U1 starter project", "[.][U1Make]")
{
    auto& presets = project_interactor->preset_interactor();
    const auto configs = workbench.preset_bundle().printer_configs | std::views::values;
    const auto u1 = std::ranges::find_if(configs, [](const auto& c)
    {
        return c.model.model == "U1"
            && std::ranges::all_of(c.tools, [](const auto& tool) { return tool.id == "0.4"; });
    });
    REQUIRE(u1 != std::ranges::end(configs));
    presets.select_printer_config((*u1).id);
    std::string standard;
    for (size_t i = 0; i < presets.print_presets().items().size(); ++i) {
        const auto& item = presets.print_presets().items().at(i);
        if (item.name.find("0.20mm Standard") != std::string::npos) standard = item.id;
    }
    REQUIRE_FALSE(standard.empty());
    presets.select_print_preset(standard);
    presets.set_enabled_extruders({true, true, true, true});
    report("starter made");
    const fs::path file = fs::path{std::getenv("U1_OUT")} / "starter.3mf";
    REQUIRE(project_interactor->save_selected_project(file, {}).has_value());
}

TEST_CASE_METHOD(U1SyncFixture, "Use the U1 starter project", "[.][U1Use]")
{
    const std::string name = GENERATE("starter.3mf", "starter.zip");
    const fs::path file = fs::path{std::getenv("U1_OUT")} / name;
    REQUIRE(fs::exists(file));
    const nlohmann::json farm = printer_list;
    auto& presets = project_interactor->preset_interactor();
    auto all_on = [&]
    {
        const auto& preset = presets.selected_printer_preset();
        return preset.materials.size() == 4 && preset.is_extruder_enabled(0)
            && preset.is_extruder_enabled(1) && preset.is_extruder_enabled(2)
            && preset.is_extruder_enabled(3);
    };

    const auto before = project_interactor->selected_project_id();
    project_interactor->file_opening_interactor().open({file});
    dispatch_until([&] { return project_interactor->selected_project_id() != before; });
    REQUIRE(project_interactor->selected_project_id() != before);
    report("opened " + name);
    CHECK(all_on());
    CHECK(presets.selected_printer_preset().print.short_name() == "0.20mm Standard");
    CHECK(project_interactor->selected_project().model().objects.empty());

    // Save goes over the opened file when the project knows its path, and asks for a name otherwise.
    outp("U1SYNC save path after ", name, ": '",
         project_interactor->selected_project().loaded_file_path().string(), "'");
    CHECK(project_interactor->selected_project().loaded_file_path().empty() == (name == "starter.zip"));

    for (int round = 0; round < 2; ++round) {
        for (const auto& printer : farm["printers"]) {
            pick(printer["uuid"]);
            report(name + ", picked " + printer["name"].get<std::string>());
            CHECK(all_on());
            CHECK(presets.selected_printer_preset().print.short_name() == "0.20mm Standard");
            for (size_t i = 0; i < 4; ++i) {
                CHECK(selected_filament_type(i)
                    == printer["tools"][std::to_string(i)]["material_package_instance"]["package"]["material"]["type"]
                           .get<std::string>());
            }
        }
        // The second round has a model on the bed.
        auto* object = project_interactor->selected_project().model().add_object();
        object->add_instance();
        Slic3r::Biz::Algorithms::ModelObject::add_volume(
            object, Slic3r::Biz::Algorithms::TriangleMesh::make_cube(10., 10., 10.));
    }

    // A one-head printer in this tab, and back.
    const auto* single = find_other_model_config();
    for (const auto& c : workbench.preset_bundle().printer_configs | std::views::values) {
        if (c.tool_count == 1 && c.material_slot_count() == 1
            && c.technology == Slic3r::Domain::PrinterTechnology::FFF) single = &c;
    }
    REQUIRE(single != nullptr);
    const std::string single_id = single->id;
    presets.select_printer_config(single_id);
    pick(farm["printers"][0]["uuid"]);
    report(name + ", one-head printer and back to the U1");
}
