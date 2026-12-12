#include <juce_audio_utils/juce_audio_utils.h>
#include "../Source/EQControls.h"
#include "../Source/PearLiteEQEngine.h"
#include "../Source/BezEQ3Engine.h"
#include "../Source/BezEQ4Engine.h"
#include "../Source/FatEQEngine.h"
#include "../Source/SmoothEQ3Engine.h"
#include "../Source/SmoothEQ2Engine.h"
#include "../Source/PearEQEngine.h"
#include "../Source/EverySlewEngine.h"
#include "../Source/Slew4Engine.h"
#include "../Source/Air4Engine.h"
#include "../Source/FastDistanceEngine.h"
#include "../Source/BiquadHiLoEngine.h"
#include "../Source/BiquadStackEngine.h"
#include "../Source/BiquadNonLinEngine.h"


#include "../Source/LoudnessMatch.h"
#include <iostream>
#include <stdexcept>
void check(bool ok,const char* text) { if(!ok) throw std::runtime_error(text); }
juce::RangedAudioParameter& param(juce::AudioProcessor& p,const juce::String& id) {
    for(auto* v:p.getParameters()) if(auto* r=dynamic_cast<juce::RangedAudioParameter*>(v);r && r->paramID==id) return *r;
    throw std::runtime_error("Missing parameter "+id.toStdString());
}
juce::ValueTree snapshot(juce::AudioProcessor& p) {
    juce::MemoryBlock bytes; p.getStateInformation(bytes);
    auto xml=juce::AudioProcessor::getXmlFromBinary(bytes.getData(),static_cast<int>(bytes.getSize()));
    check(xml!=nullptr,"Invalid saved state"); return juce::ValueTree::fromXml(*xml);
}
void restore(juce::AudioProcessor& p,const juce::ValueTree& state) {
    auto xml=state.createXml(); juce::MemoryBlock bytes; juce::AudioProcessor::copyXmlToBinary(*xml,bytes);
    p.setStateInformation(bytes.getData(),static_cast<int>(bytes.getSize()));
}
juce::String key(int model,const char* property) { return controls::prefix(model)+property; }
struct UI {
    std::unique_ptr<juce::AudioProcessorEditor> editor;
    explicit UI(juce::AudioProcessor& p):editor(p.createEditor()) {}
    juce::Component& component(const char* id) {
        for(auto* c:editor->getChildComponent(0)->getChildren()) if(c->getComponentID()==id) return *c;
        throw std::runtime_error("Missing UI component");
    }
    void click(const char* id) { dynamic_cast<juce::TextButton&>(component(id)).onClick(); }
    void select(int model) {
        for(auto* c:editor->getChildComponent(0)->getChildren()) if(auto* combo=dynamic_cast<juce::ComboBox*>(c);combo && combo->getName()=="EQ model") combo->setSelectedId(model+1,juce::sendNotificationSync);
    }
    void refresh(int model) { select(model==0?1:0); select(model); }
};
void fill(juce::AudioBuffer<double>& b,int base) {
    for(int i=0;i<b.getNumSamples();++i) {
        const auto t=static_cast<double>(base+i)/48000.;
        b.setSample(0,i,.11*std::sin(t*2*3.141592653589793*997)+.03*std::sin(t*2*3.141592653589793*213));
        b.setSample(1,i,.07*std::sin(t*2*3.141592653589793*521));
    }
}
template<class Engine> void learn(juce::AudioProcessor& p,UI& ui,int model) {
    ui.select(model);
    param(p,controls::originalId(model)).setValueNotifyingHost(0);
    p.setProcessingPrecision(juce::AudioProcessor::doublePrecision);
    p.setRateAndBufferSizeDetails(48000,256); p.prepareToPlay(48000,256);
    Engine reference; reference.reset(48000);
    for(int i=0;i<controls::count(model);++i) reference.setParameter(i,param(p,controls::id(model,i)).getValue());
    LoudnessMatch expected; expected.prepare(48000); expected.start();
    juce::AudioBuffer<double> b(2,256),wet(2,256); juce::MidiBuffer midi;
    ui.click("learnMatch");
    int base=0;
    for(;base<48000*4;base+=256) {
        fill(b,base); wet.makeCopyOf(b);
        double* data[]{wet.getWritePointer(0),wet.getWritePointer(1)};
        wet.applyGain(juce::Decibels::decibelsToGain(static_cast<double>(param(p,controls::inputId(model)).convertFrom0to1(param(p,controls::inputId(model)).getValue()))));
        reference.processDoubleReplacing(data,data,256);
        wet.applyGain(juce::Decibels::decibelsToGain(static_cast<double>(param(p,controls::outputId(model)).convertFrom0to1(param(p,controls::outputId(model)).getValue()))));
        for(int i=0;i<256;++i) expected.sample(b.getSample(0,i),b.getSample(1,i),wet.getSample(0,i),wet.getSample(1,i));
        p.processBlock(b,midi);
        for(int c=0;c<2;++c) for(int i=0;i<256;++i) check(b.getSample(c,i)==wet.getSample(c,i),"Learning changes unmatched EQ output");
    }
    check(expected.finish()==LoudnessMatch::Result::success,"Reference passage not learnable");
    ui.click("learnMatch"); // Finish after four seconds, using the real audio-thread command.
    for(int block=0;block<8;++block,base+=256) {
        fill(b,base); wet.makeCopyOf(b);
        double* data[]{wet.getWritePointer(0),wet.getWritePointer(1)};
        wet.applyGain(juce::Decibels::decibelsToGain(static_cast<double>(param(p,controls::inputId(model)).convertFrom0to1(param(p,controls::inputId(model)).getValue()))));
        reference.processDoubleReplacing(data,data,256);
        wet.applyGain(juce::Decibels::decibelsToGain(static_cast<double>(param(p,controls::outputId(model)).convertFrom0to1(param(p,controls::outputId(model)).getValue()))));
        p.processBlock(b,midi);
        if(block==7) {
            auto saved=snapshot(p);
            const auto db=static_cast<float>(saved.getProperty(key(model,"matchDb")));
            check(static_cast<bool>(saved.getProperty(key(model,"hasMatch"))),"Learned match not saved");
            check(std::abs(db-expected.trimDb)<1.e-4,"Learned trim differs from original-engine measurement");
            check(std::abs(static_cast<double>(saved.getProperty(key(model,"inputLufs")))-expected.inputLufs)<1.e-4,"Measured input LUFS wrong");
            const auto gain=std::pow(10.,static_cast<double>(db)/20.);
            for(int c=0;c<2;++c) for(int i=0;i<256;++i) check(std::abs(b.getSample(c,i)-wet.getSample(c,i)*gain)<1.e-12,"Gain is not applied exactly once after the engine");
            std::cout<<controls::modelName(model)<<": learned "<<db<<" dB, expected "<<expected.trimDb<<'\n';
        }
    }
    ui.refresh(model);
    auto& label=dynamic_cast<juce::Label&>(ui.component("matchReadout"));
    check(label.getText().contains("dB") && !label.getText().contains("--"),"Learned readout missing");
    check(label.getFont().getHeight()<=14,"Applied gain readout too prominent");
    for(const char* id:{"learnMatch","resetMatch","matchEnabled","abOriginal","matchReadout","matchStatus"})
        check(ui.editor->getLocalBounds().contains(ui.component(id).getBounds()),"Matching controls outside editor");
    p.releaseResources();
}
template<class Engine> void verifyAppliedAfterSwitch(juce::AudioProcessor& p,int model) {
    param(p,"model").setValueNotifyingHost(param(p,"model").convertTo0to1(static_cast<float>(model)));
    Engine reference; reference.reset(48000);
    for(int i=0;i<controls::count(model);++i) reference.setParameter(i,param(p,controls::id(model,i)).getValue());
    juce::AudioBuffer<double> b(2,256),wet(2,256); juce::MidiBuffer midi;
    const auto saved=snapshot(p);
    const auto db=static_cast<double>(saved.getProperty(key(model,"matchDb")));
    const auto gain=param(p,controls::matchId(model)).getValue()>.5f?std::pow(10.,db/20.):1.;
    for(int block=0;block<8;++block) {
        fill(b,block*256); wet.makeCopyOf(b);
        double* data[]{wet.getWritePointer(0),wet.getWritePointer(1)};
        wet.applyGain(juce::Decibels::decibelsToGain(static_cast<double>(param(p,controls::inputId(model)).convertFrom0to1(param(p,controls::inputId(model)).getValue()))));
        reference.processDoubleReplacing(data,data,256);
        wet.applyGain(juce::Decibels::decibelsToGain(static_cast<double>(param(p,controls::outputId(model)).convertFrom0to1(param(p,controls::outputId(model)).getValue())))); p.processBlock(b,midi);
        if(block==7) for(int c=0;c<2;++c) for(int i=0;i<256;++i)
            check(std::abs(b.getSample(c,i)-wet.getSample(c,i)*gain)<1.e-12,"Model switch did not apply that model's learned adjustment/enable setting");
    }
    check(p.getLatencySamples()==controls::latency(model),"Model switch did not update host latency");
}
template<class T> void original(juce::AudioProcessor& p,int model) {
    param(p,"model").setValueNotifyingHost(param(p,"model").convertTo0to1(static_cast<float>(model)));
    param(p,controls::originalId(model)).setValueNotifyingHost(1);
    p.setProcessingPrecision(std::is_same_v<T,float>?juce::AudioProcessor::singlePrecision:juce::AudioProcessor::doublePrecision);
    p.prepareToPlay(48000,37);
    juce::AudioBuffer<T> b(2,37); juce::MidiBuffer midi;

    std::array<std::array<T,2>,2> history{};
    for(int block=0;block<8;++block) {
        const auto frames=block%3==0?1:block%3==1?2:37; b.setSize(2,frames);
        for(int c=0;c<2;++c) for(int i=0;i<frames;++i) b.setSample(c,i,static_cast<T>(.15*std::sin((block*37+i)*.07*(c+1))));
        juce::AudioBuffer<T> dry; dry.makeCopyOf(b);
        p.processBlock(b,midi);
        const auto delay=controls::latency(model);
        for(int i=0;i<frames;++i) {
            for(int c=0;c<2;++c) check(b.getSample(c,i)==(delay?history[static_cast<size_t>(delay-1)][static_cast<size_t>(c)]:dry.getSample(c,i)),"Original A/B delay is wrong");
            history[1]=history[0]; history[0]={dry.getSample(0,i),dry.getSample(1,i)};
        }
    }
    p.releaseResources();
}
void comparisonChecks(const juce::ValueTree& learned) {
    std::unique_ptr<juce::AudioProcessor> p(createPluginFilter());
    restore(*p,learned);
    UI ui(*p);
    check(!ui.component("blindCompare").isEnabled(),"Blind comparison requires two slots");
    ui.select(1);
    ui.click("saveA");
    check(!ui.component("blindCompare").isEnabled(),"Blind comparison enabled with one slot");
    const auto a=snapshot(*p);

    auto& out=param(*p,controls::outputId(1));
    out.setValueNotifyingHost(out.convertTo0to1(-6.f));
    param(*p,controls::linkId(1)).setValueNotifyingHost(1);
    ui.click("resetMatch");
    learn<BezEQ3Engine>(*p,ui,1);
    ui.click("saveB");
    const auto b=snapshot(*p);
    check(std::abs(static_cast<double>(a[key(1,"matchDb")])-static_cast<double>(b[key(1,"matchDb")]))>1,
          "The same EQ model must have different learned gains in the comparison fixture");

    auto checkSound=[&](const juce::ValueTree& expected,int slot) {
        const auto current=snapshot(*p);
        check(static_cast<int>(current["lastComparison"])==slot,"Wrong comparison slot selected");
        for(const auto& child:expected) {
            if(!child.hasProperty("id")) continue;
            const auto paramId=child["id"];
            const auto recalled=current.getChildWithProperty("id",paramId);
            check(recalled.isValid() && recalled["value"]==child["value"],"Comparison lost an EQ parameter");
        }
        for(int model=0;model<controls::modelCount;++model) for(const char* property:{"matchDb","hasMatch","inputLufs","outputLufs"})
            check(current[key(model,property)]==expected[key(model,property)],"Comparison lost learned LUFS state");
    };
    ui.click("recallA");
    checkSound(a,0);

    // Check compensation on the first block after recall, before a normal gain ramp would settle.
    p->setProcessingPrecision(juce::AudioProcessor::doublePrecision);
    p->prepareToPlay(48000,256);
    BezEQ3Engine direct;
    direct.reset(48000);
    ui.click("recallB");
    checkSound(b,1);
    for(int i=0;i<controls::count(1);++i)
        direct.setParameter(i,param(*p,controls::id(1,i)).getValue());
    juce::AudioBuffer<double> samples(2,256),expected(2,256);
    juce::MidiBuffer midi;
    fill(samples,0); expected.makeCopyOf(samples);
    double* channels[]{expected.getWritePointer(0),expected.getWritePointer(1)};
    direct.processDoubleReplacing(channels,channels,256);
    p->processBlock(samples,midi);
    const auto gain=std::pow(10.,static_cast<double>(b[key(1,"matchDb")])/20.);
    for(int ch=0;ch<2;++ch) for(int i=0;i<256;++i)
        check(std::abs(samples.getSample(ch,i)-expected.getSample(ch,i)*std::pow(10.,-6./20.)*gain)<1.e-12,"Slot gain was not applied on switching");

    // Saving another model to A retains B and carries the selected model with it.
    ui.select(0);
    ui.click("saveA");
    const auto crossModel=snapshot(*p);
    ui.click("recallB"); checkSound(b,1);
    ui.click("recallA"); checkSound(crossModel,0);
    ui.click("recallB");
    auto& spectrumToggle=dynamic_cast<juce::TextButton&>(ui.component("showSpectrum"));
    spectrumToggle.setToggleState(true,juce::dontSendNotification);
    ui.click("showSpectrum");
    const auto tallHeight=ui.editor->getHeight();
    check(tallHeight>830 && ui.component("spectrum").isVisible(),"Spectrum fixture is not expanded");
    ui.click("blindCompare");
    auto checkBlind=[&] {
        for(auto* child:ui.editor->getChildComponent(0)->getChildren()) {
            const auto id=child->getComponentID();
            check(child->isVisible()==(id=="blindOne" || id=="blindTwo" || id=="reveal"),"Blind mode leaked controls or meters");
        }
    };
    checkBlind();
    check(ui.editor->getHeight()==tallHeight,"Blind mode changed the editor height");
    const auto first=static_cast<int>(snapshot(*p)["lastComparison"]);
    check(first==0 || first==1,"Blind slot 1 has an invalid mapping");
    int last=first;
    for(const int number:{0,1,1,0,1}) {
        const auto id=number==0?"blindOne":"blindTwo";
        ui.click(id);
        last=first ^ number;
        checkSound(last==0?crossModel:b,last);
        check(dynamic_cast<juce::Button&>(ui.component(id)).getToggleState(),"Blind choice was not highlighted");
        checkBlind();
        check(ui.editor->getHeight()==tallHeight,"Blind choice leaked the model through the editor height");
    }
    ui.click("reveal");
    check(ui.component("spectrum").isVisible(),"Reveal did not restore the spectrum");
    check(ui.editor->getHeight()==(last==1?tallHeight:830),"Reveal did not restore the current model layout");
    const auto active=last==0?"recallA":"recallB";
    check(dynamic_cast<juce::Button&>(ui.component(active)).getToggleState(),"Reveal did not highlight the auditioned slot");
    check(ui.component("blindCompare").isVisible() && !ui.component("blindOne").isVisible() && !ui.component("blindTwo").isVisible(),"Reveal did not restore the UI");
    checkSound(last==0?crossModel:b,last);
    auto session=snapshot(*p);
    ui.editor.reset();
    p.reset(createPluginFilter());
    restore(*p,session);
    ui.editor.reset(p->createEditor());
    check(ui.component("blindCompare").isEnabled(),"Project lost comparison slots");
    ui.click("recallA"); checkSound(crossModel,0);
    ui.click("recallB"); checkSound(b,1);
}

int main() try {
    juce::ScopedJuceInitialiser_GUI init;
    std::unique_ptr<juce::AudioProcessor> p(createPluginFilter()); UI ui(*p);
    param(*p,controls::id(0,2)).setValueNotifyingHost(.1f);
    param(*p,controls::id(1,2)).setValueNotifyingHost(.9f);
    auto& in=param(*p,controls::inputId(0)); auto& out=param(*p,controls::outputId(0));
    in.setValueNotifyingHost(in.convertTo0to1(3)); out.setValueNotifyingHost(out.convertTo0to1(-2));
    learn<PearLiteEQEngine>(*p,ui,0); learn<BezEQ3Engine>(*p,ui,1);
    for(int model=2;model<controls::modelCount;++model) param(*p,controls::id(model,0)).setValueNotifyingHost(.7f);
    learn<FatEQEngine>(*p,ui,2);
    learn<SmoothEQ3Engine>(*p,ui,3);
    learn<SmoothEQ2Engine>(*p,ui,4);
    learn<PearEQEngine>(*p,ui,5);
    learn<EverySlewEngine>(*p,ui,6);
    learn<Slew4Engine>(*p,ui,7);
    learn<Air4Engine>(*p,ui,8);
    learn<FastDistanceEngine>(*p,ui,12);
    learn<BezEQ4Engine>(*p,ui,13);
    learn<BiquadHiLoEngine>(*p,ui,9);
    param(*p,controls::id(10,1)).setValueNotifyingHost(.65f);
    learn<BiquadStackEngine>(*p,ui,10);
    param(*p,controls::id(11,0)).setValueNotifyingHost(0.f);
    param(*p,controls::id(11,2)).setValueNotifyingHost(.3f);
    learn<BiquadNonLinEngine>(*p,ui,11);


    in.setValueNotifyingHost(in.getDefaultValue()); out.setValueNotifyingHost(out.getDefaultValue());
    const auto learned=snapshot(*p);
    comparisonChecks(learned);
    const double db0=learned.getProperty(key(0,"matchDb")),db1=learned.getProperty(key(1,"matchDb"));
    check(std::abs(db0-db1)>.1,"Model matches were shared");
    // Relearn with compensation already enabled: it must still measure before matching.
    ui.select(1); p->prepareToPlay(48000,256); ui.click("learnMatch");
    juce::AudioBuffer<double> b(2,256); juce::MidiBuffer midi;
    for(int base=0;base<48000*4;base+=256) { fill(b,base); p->processBlock(b,midi); }
    ui.click("learnMatch"); fill(b,0); p->processBlock(b,midi);
    check(std::abs(static_cast<double>(snapshot(*p).getProperty(key(1,"matchDb")))-db1)<1.e-4,"Relearning measured compensated output");
    p->releaseResources();
    param(*p,controls::matchId(1)).setValueNotifyingHost(0);
    ui.select(0); p->prepareToPlay(48000,256);
    verifyAppliedAfterSwitch<BezEQ3Engine>(*p,1); verifyAppliedAfterSwitch<PearLiteEQEngine>(*p,0);
    verifyAppliedAfterSwitch<FatEQEngine>(*p,2);
    verifyAppliedAfterSwitch<SmoothEQ3Engine>(*p,3);
    verifyAppliedAfterSwitch<SmoothEQ2Engine>(*p,4);
    verifyAppliedAfterSwitch<PearEQEngine>(*p,5);
    verifyAppliedAfterSwitch<EverySlewEngine>(*p,6);
    verifyAppliedAfterSwitch<Slew4Engine>(*p,7);
    verifyAppliedAfterSwitch<Air4Engine>(*p,8);
    verifyAppliedAfterSwitch<FastDistanceEngine>(*p,12);
    verifyAppliedAfterSwitch<BezEQ4Engine>(*p,13);
    verifyAppliedAfterSwitch<BiquadHiLoEngine>(*p,9);
    verifyAppliedAfterSwitch<BiquadStackEngine>(*p,10);
    verifyAppliedAfterSwitch<BiquadNonLinEngine>(*p,11);


    p->releaseResources();
    for(int model=0;model<controls::modelCount;++model) { original<float>(*p,model); original<double>(*p,model); }
    for(int model=0;model<controls::modelCount;++model) {
        param(*p,controls::originalId(model)).setValueNotifyingHost(model%2?1.f:0.f);
        param(*p,controls::matchId(model)).setValueNotifyingHost(model%2?0.f:1.f);
    }
    for(int model:{0,1,2,3,4,5,6,7,8,9,10,11,12,13,0,1}) {
        ui.select(model);
        check(dynamic_cast<juce::TextButton&>(ui.component("matchEnabled")).getToggleState()==(model%2==0),"Model match enable not recalled");
        check(dynamic_cast<juce::TextButton&>(ui.component("abOriginal")).getToggleState()==(model%2==1),"Model A/B not recalled");
    }
    juce::MemoryBlock bytes; p->getStateInformation(bytes);
    std::unique_ptr<juce::AudioProcessor> restored(createPluginFilter());
    restored->setStateInformation(bytes.getData(),static_cast<int>(bytes.getSize()));
    for(int model=0;model<controls::modelCount;++model) {
        const auto recalled=snapshot(*restored);
        check(recalled.getProperty(key(model,"matchDb"))==learned.getProperty(key(model,"matchDb")),"Session lost a learned trim");
        check(static_cast<bool>(recalled.getProperty(key(model,"hasMatch"))),"Session lost learned flag");
        check(param(*restored,controls::originalId(model)).getValue()==param(*p,controls::originalId(model)).getValue(),"Session lost A/B");
        check(param(*restored,controls::matchId(model)).getValue()==param(*p,controls::matchId(model)).getValue(),"Session lost match enable");
    }
    // Sessions saved before BezEQ4 lack its bank and learned match.
    auto thirteen=learned.createCopy();
    for(int i=thirteen.getNumChildren();--i>=0;)
        if(thirteen.getChild(i).getProperty("id").toString().startsWith(controls::prefix(13))) thirteen.removeChild(i,nullptr);
    for(const char* property:{"matchDb","hasMatch","inputLufs","outputLufs"}) thirteen.removeProperty(key(13,property),nullptr);
    thirteen.getChildWithProperty("id","model").setProperty("value",12,nullptr);
    restore(*restored,thirteen);
    check(param(*restored,"model").convertFrom0to1(param(*restored,"model").getValue())==12,"FastDistance selection lost");
    for(int i=0;i<controls::count(13);++i)
        check(param(*restored,controls::id(13,i)).getValue()==.5f,"Old session lost BezEQ4 default");
    check(!static_cast<bool>(snapshot(*restored).getProperty(key(13,"hasMatch"))),"Old session invented a BezEQ4 match");
    // The twelve-model release has no FastDistance bank.
    auto twelve=thirteen.createCopy();
    for(int i=twelve.getNumChildren();--i>=0;)
        if(twelve.getChild(i).getProperty("id").toString().startsWith("fastdistance_")) twelve.removeChild(i,nullptr);
    for(const char* property:{"matchDb","hasMatch","inputLufs","outputLufs"}) twelve.removeProperty(key(12,property),nullptr);
    twelve.getChildWithProperty("id","model").setProperty("value",11,nullptr);
    restore(*restored,twelve);
    check(param(*restored,"model").convertFrom0to1(param(*restored,"model").getValue())==11,"Twelve-model selection lost");
    check(param(*restored,controls::id(12,0)).getValue()==0.f,"Twelve-model session lost FastDistance default");
    check(!static_cast<bool>(snapshot(*restored).getProperty(key(12,"hasMatch"))),"Old session invented FastDistance match");
    // Nine-model sessions keep every old bank and initialize the new filters.
    auto nine=thirteen.createCopy();
    for(int i=nine.getNumChildren();--i>=0;) {
        const auto id=nine.getChild(i).getProperty("id").toString();
        if(id.startsWith("biquad") || id.startsWith("fastdistance_")) nine.removeChild(i,nullptr);
    }
    for(int model=9;model<controls::modelCount;++model)
        for(const char* property:{"matchDb","hasMatch","inputLufs","outputLufs"}) nine.removeProperty(key(model,property),nullptr);
    nine.getChildWithProperty("id","model").setProperty("value",8,nullptr);
    restore(*restored,nine);
    check(param(*restored,"model").convertFrom0to1(param(*restored,"model").getValue())==8,"Nine-model session lost selection");
    for(int model=0;model<9;++model) {
        for(int i=0;i<controls::count(model);++i) check(param(*restored,controls::id(model,i)).getValue()==param(*p,controls::id(model,i)).getValue(),"Nine-model session lost controls");
        check(snapshot(*restored).getProperty(key(model,"matchDb"))==learned.getProperty(key(model,"matchDb")),"Nine-model session lost match");
    }
    for(int model=9;model<controls::modelCount;++model) {
        for(int i=0;i<controls::count(model);++i) check(std::abs(param(*restored,controls::id(model,i)).getValue()-controls::defaultValue(model,i))<1.e-6,"New Biquad default incorrect");
        check(!static_cast<bool>(snapshot(*restored).getProperty(key(model,"hasMatch"))),"Old session invented Biquad match");
    }
    // Loading an eight-model session preserves all old banks and initializes Air4.
    auto eight=thirteen.createCopy();
    for(int i=eight.getNumChildren();--i>=0;)
        if(eight.getChild(i).getProperty("id").toString().startsWith("air4_") || eight.getChild(i).getProperty("id").toString().startsWith("biquad") || eight.getChild(i).getProperty("id").toString().startsWith("fastdistance_")) eight.removeChild(i,nullptr);
    for(int model=8;model<controls::modelCount;++model) for(const char* property:{"matchDb","hasMatch","inputLufs","outputLufs"}) eight.removeProperty(key(model,property),nullptr);
    eight.getChildWithProperty("id","model").setProperty("value",7,nullptr);
    restore(*restored,eight);
    check(std::abs(param(*restored,"model").convertFrom0to1(param(*restored,"model").getValue())-7.f)<1.e-6,"Eight-model session lost Slew4 selection");
    for(int model=0;model<8;++model) {
        for(int i=0;i<controls::count(model);++i) check(param(*restored,controls::id(model,i)).getValue()==param(*p,controls::id(model,i)).getValue(),"Eight-model session lost controls");
        check(snapshot(*restored).getProperty(key(model,"matchDb"))==learned.getProperty(key(model,"matchDb")),"Eight-model session lost learned match");
    }
    for(int i=0;i<controls::count(8);++i) check(std::abs(param(*restored,controls::id(8,i)).getValue()-controls::defaultValue(8,i))<1.e-6,"Eight-model session lost Air4 defaults");
    check(!static_cast<bool>(snapshot(*restored).getProperty(key(8,"hasMatch"))),"Eight-model session invented Air4 match");
    auto previous=thirteen.createCopy();
    for(int i=previous.getNumChildren();--i>=0;) {
        const auto id=previous.getChild(i).getProperty("id").toString();
        if(id.startsWith("everyslew_") || id.startsWith("slew4_") || id.startsWith("air4_") || id.startsWith("biquad") || id.startsWith("fastdistance_")) previous.removeChild(i,nullptr);
    }
    for(int model=6;model<controls::modelCount;++model) for(const char* property:{"matchDb","hasMatch","inputLufs","outputLufs"}) previous.removeProperty(key(model,property),nullptr);
    previous.getChildWithProperty("id","model").setProperty("value",5,nullptr);
    restore(*restored,previous);
    check(std::abs(param(*restored,"model").convertFrom0to1(param(*restored,"model").getValue())-5.f)<1.e-6,"Old six-model session lost PearEQ selection");
    for(int model=0;model<6;++model) {
        for(int i=0;i<controls::count(model);++i) check(param(*restored,controls::id(model,i)).getValue()==param(*p,controls::id(model,i)).getValue(),"Six-model session lost controls");
        check(snapshot(*restored).getProperty(key(model,"matchDb"))==learned.getProperty(key(model,"matchDb")),"Six-model session lost learned match");
    }
    for(int model=6;model<controls::modelCount;++model) {
        for(int i=0;i<controls::count(model);++i) check(std::abs(param(*restored,controls::id(model,i)).getValue()-controls::defaultValue(model,i))<1.e-6,"Six-model session lost slew defaults");
        check(!static_cast<bool>(snapshot(*restored).getProperty(key(model,"hasMatch"))),"Six-model session invented slew match");
    }
    auto old=learned.createCopy();
    for(int i=old.getNumChildren();--i>=0;) {
        const auto id=old.getChild(i).getProperty("id").toString();
        if(id!="model" && !id.startsWith("pear_") && !id.startsWith("bez_")) old.removeChild(i,nullptr);
    }
    for(int model=2;model<controls::modelCount;++model) for(const char* property:{"matchDb","hasMatch","inputLufs","outputLufs"}) old.removeProperty(key(model,property),nullptr);
    old.getChildWithProperty("id","model").setProperty("value",1,nullptr);
    restore(*restored,old);
    check(param(*restored,"model").convertFrom0to1(param(*restored,"model").getValue())==1,"Old BezEQ3 session selected another model");
    for(int model=2;model<controls::modelCount;++model) for(int i=0;i<controls::count(model);++i)
        check(std::abs(param(*restored,controls::id(model,i)).getValue()-controls::defaultValue(model,i))<1.e-6,"Old session missing new defaults");
    for(int model:{0,1}) {
        check(snapshot(*restored).getProperty(key(model,"matchDb"))==learned.getProperty(key(model,"matchDb")),"Old session lost original learned match");
        for(int i=0;i<controls::count(model);++i) check(param(*restored,controls::id(model,i)).getValue()==param(*p,controls::id(model,i)).getValue(),"Old session lost original tone controls");
    }
    for(int model=2;model<controls::modelCount;++model) check(!static_cast<bool>(snapshot(*restored).getProperty(key(model,"hasMatch"))),"Old session invented a new learned match");
    auto legacyModel=old.getChildWithProperty("id","model");
    legacyModel.setProperty("value",0,nullptr);
    restore(*restored,old);
    check(param(*restored,"model").getValue()==0,"Saved PearLiteEQ selection was replaced by the new default");
    old.removeChild(legacyModel,nullptr);
    auto& restoredModel=param(*restored,"model");
    restoredModel.setValueNotifyingHost(restoredModel.convertTo0to1(13));
    restore(*restored,old);
    check(param(*restored,"model").getValue()==0,"Legacy state without a model lost the original default");
    // Reset the new EverySlew bank without clearing Slew4 or changing its original controls.
    ui.select(6);
    const auto slewValue=param(*p,controls::id(6,0)).getValue();
    ui.click("resetMatch");
    const auto slewReset=snapshot(*p);
    check(!static_cast<bool>(slewReset.getProperty(key(6,"hasMatch"))) && static_cast<bool>(slewReset.getProperty(key(7,"hasMatch"))),"Slew reset crossed model banks");
    check(param(*p,controls::id(6,0)).getValue()==slewValue,"Slew reset changed original controls");
    ui.select(1); const auto tone=param(*p,controls::id(1,2)).getValue();
    ui.click("resetMatch"); auto reset=snapshot(*p);
    check(!static_cast<bool>(reset.getProperty(key(1,"hasMatch"))) && static_cast<bool>(reset.getProperty(key(0,"hasMatch"))),"Reset did not isolate one bank");
    check(param(*p,controls::id(1,2)).getValue()==tone,"Reset match changed EQ");
    // Model switch cancels learning, including while host bypass is active.
    for(bool bypass:{false,true}) {
        ui.select(0); param(*p,controls::originalId(0)).setValueNotifyingHost(0);
        p->prepareToPlay(48000,256); ui.click("learnMatch");
        for(int n=0;n<220;++n) { fill(b,n*256); p->processBlock(b,midi); }
        ui.select(1); fill(b,0);
        if(bypass) p->processBlockBypassed(b,midi); else p->processBlock(b,midi);
        ui.refresh(1);
        check(dynamic_cast<juce::TextButton&>(ui.component("learnMatch")).getButtonText()=="Learn Match","Switch failed to cancel learning");
        check(snapshot(*p).getProperty(key(0,"matchDb"))==learned.getProperty(key(0,"matchDb")),"Canceled learn lost previous match");
        p->releaseResources();
    }
    ui.select(0); p->prepareToPlay(48000,256); ui.click("learnMatch");
    for(int n=0;n<220;++n) { fill(b,n*256); p->processBlock(b,midi); }
    for(int n=0;n<700;++n) { fill(b,n*256); p->processBlockBypassed(b,midi); }
    ui.click("learnMatch"); fill(b,0); p->processBlock(b,midi); ui.refresh(0);
    check(dynamic_cast<juce::Label&>(ui.component("matchStatus")).getText().contains("Not enough audio"),"Bypass counted toward learning");
    p->releaseResources();
    // Silent learn pauses indefinitely and preserves last successful match.
    p->prepareToPlay(48000,256); ui.click("learnMatch");
    for(int n=0;n<3000;++n) { b.clear(); p->processBlock(b,midi); }
    ui.click("learnMatch"); b.clear(); p->processBlock(b,midi);
    check(snapshot(*p).getProperty(key(0,"matchDb"))==learned.getProperty(key(0,"matchDb")),"Silent learn replaced match");
    p->releaseResources();
    // Automatic completion at fifteen seconds of accepted windows.
    ui.select(1); param(*p,controls::originalId(1)).setValueNotifyingHost(0);
    p->prepareToPlay(48000,256); ui.click("learnMatch");
    for(int n=0;n<3000;++n) { fill(b,n*256); p->processBlock(b,midi); }
    ui.refresh(1);
    check(static_cast<bool>(snapshot(*p).getProperty(key(1,"hasMatch"))),"Automatic learn failed");
    check(dynamic_cast<juce::TextButton&>(ui.component("learnMatch")).getButtonText()=="Learn Match","Automatic learn did not stop");
    p->releaseResources();
    std::cout<<"Per-model LUFS learning, fixed gain, dry A/B, session recall, reset, switch/bypass cancellation and silence passed\n";
} catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
