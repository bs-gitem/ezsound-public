bool FxController::applyStudioDataAction(const String& action,const String& target,const var& value,String& error)
{
    if(action=="effect" && (value.isDouble() || value.isInt())){
        const StringArray names{"clarity","ambience","surround","dynamicboost","bass"};
        const FxEffects::EffectType effects[]{FxEffects::Fidelity,FxEffects::Ambience,FxEffects::Surround,FxEffects::DynamicBoost,FxEffects::Bass};
        const auto index=names.indexOf(target);const auto level=float(value);
        if(index<0 || !std::isfinite(level) || level<0 || level>10)error="Expected a known effect and level from 0 to 10";
        else setEffectValue(effects[index],level);
    }else if(action=="eq" && (value.isDouble() || value.isInt())){
        const auto amount=float(value);
        if(!std::isfinite(amount))error="Expected a finite value";
        else if(target=="master_gain" && amount>=-20 && amount<=20)setMasterGain(amount);
        else if(target=="balance" && amount>=-20 && amount<=20)setBalance(amount);
        else if(target=="volume_leveling" && amount>=0 && amount<=4)setVolumeLeveling(amount);
        else if(target=="filter_q" && amount>=1 && amount<=3)setFilterQ(amount);
        else if(target=="num_bands" && (amount==5 || amount==10 || amount==15 || amount==20 || amount==31))setNumEqBands(int(amount));
        else error="Invalid EQ control or value";
    }else if(action=="output" && value.isString()){
        error=setOutputRequest(value.toString(),false);
    }else if(action=="band" && (value.isDouble() || value.isInt())){
        int band=target.getIntValue();float gain=float(value);
        if(band<1 || band>getNumEqBands() || String(band)!=target || !std::isfinite(gain) || gain<-12 || gain>12)
            error="Invalid one-based EQ band or gain";
        else setEqBandBoostCut(band-1,gain);
    }else if(action=="preset" && value.isString()){
        if(!setPreset(value.toString(),false))error="Preset unavailable";
    }else return false;
    return true;
}

