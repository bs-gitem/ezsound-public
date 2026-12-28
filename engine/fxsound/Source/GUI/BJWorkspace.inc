var FxProView::studioState()
{
    auto* state=new DynamicObject();
    auto* panels=new DynamicObject();
    for(auto pair:studioPanels())
        panels->setProperty(pair.first,pair.second->isDetached());
    state->setProperty("panels",var(panels));
    state->setProperty("editor",showingCurve?"curve":"faders");
    state->setProperty("analyzer",FxVisualizer::modeKey(visualizer_.getMode()));
    return var(state);
}
String FxProView::studioAction(const String& action,const String& target,const var& value)
{
    if(action=="panel" && value.isBool()){
        for(auto pair:studioPanels()){
            if(target==pair.first){if(bool(value))pair.second->open();else pair.second->dock();return {};}
        }
        return "Unknown panel";
    }
    if(action=="analyzer"){
        const auto key=value.toString();
        for (int mode=0;mode<FxVisualizer::modeCount;++mode) {
            if (key==FxVisualizer::modeKey(mode)) {visualizer_.setMode(mode);return {};}
        }
        return "Unknown analyzer mode";
    }
    if(action=="edit"){
        if(target=="flat"){flatButton.onClick();return {};}
        if(target=="undo"){
            if (previous.empty()) return "No EQ edit to undo";
            undoButton.onClick();
            return {};
        }
        if(target=="compare"){compareButton.onClick();return {};}
    }
    if(action=="tv" && value.isBool()){
        tv_mode_.setToggleState(bool(value),dontSendNotification);
        tv_mode_.onClick();return {};
    }
    if(action=="edit" && (target=="curve" || target=="faders")){
        if(showingCurve!=(target=="curve"))viewButton.onClick();
        return {};
    }
    if(action=="quick_preset")
        for (auto* b : quick_presets_) if (b->getButtonText().equalsIgnoreCase(target)) { b->onClick(); return {}; }
    return "Unknown command or invalid arguments";
}
bool FxProView::studioPreview(const File& file,bool demo)
{
    const auto bounds=visualizer_.getLocalBounds();
    if(bounds.isEmpty())return false;
    auto image=demo?visualizer_.demoFrame():visualizer_.createComponentSnapshot(bounds,true,jmin(2.f,1600.f/bounds.getWidth()));
    FileOutputStream stream(file);
    return stream.openedOk() && PNGImageFormat().writeImageToStream(image,stream);
}
