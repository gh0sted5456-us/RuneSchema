json ResolveNpcPreview(json preview) {
        Resolve(preview["Rows"],TEXT("/Script/Dominion.ItemData"));
        for(auto& row:preview["Rows"])if(row["AssetPath"].is_string()) {
            auto* item=ActorHelper::ResolveObject(to_generic_string(row["AssetPath"].get<std::string>()));
            auto* property=item?TextField(item,TEXT("Slot")):nullptr;
            UEnum* enumeration=nullptr;int64 number=0;
            if(auto* field=CastField<FEnumProperty>(property);field && field->GetUnderlyingProperty()) {
                enumeration=field->GetEnum();number=field->GetUnderlyingProperty()->GetSignedIntPropertyValue(field->ContainerPtrToValuePtr<void>(item));
            }else if(auto* field=CastField<FByteProperty>(property)) {
                enumeration=field->GetEnum().Get();number=field->GetUnsignedIntPropertyValue(field->ContainerPtrToValuePtr<void>(item));
            }
            if(!enumeration)continue;
            auto name=to_string(enumeration->GetNameByValue(number).ToString());
            if(const auto colon=name.rfind(':');colon!=name.npos)name=name.substr(colon+1);
            row["Slot"]=name;
        }
        NpcSaveExport::ApplyResolved(preview);
        preview["Status"]="Preview ready. Unresolved equipment is omitted with warnings. Export is disabled until you enable and place the NPC.";
    return preview;
}
void PumpNpcExport() {
    NpcExportRequests::Available=true;
    auto request=NpcExportRequests::Take();if(!request)return;
    try {
        auto preview=ResolveNpcPreview(std::move(*request));
        NpcExportRequests::Publish(preview);
    }catch(const std::exception& e){NpcExportRequests::Publish({{"Status",e.what()}});}
}
