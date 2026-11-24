// Included beside the bounded HTML tokenizer; all choices must be backed by exact page captions.
struct FSourceOption { FString Id, Name; };
struct FSourceGroup { FString Name, RankGroup, Type; TArray<FSourceOption> Options; };
FString LabelHash(const FString &Name)
{
    FTCHARToUTF8 Utf8(*Name); TArray<uint8> Bytes; Bytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()),Utf8.Length()); return Sha256(Bytes);
}
bool AdvancedProductOptions(const TArray<FNode> &Nodes,FProductSource &P,TMap<FString,double> &Dimensions,bool &Handled)
{
    TArray<FSourceGroup> Groups;
    for (int32 I=1;I<Nodes.Num();++I)
    {
        if (!Nodes[I].Has(TEXT("option_area_table")) || !Nodes[I].Has(TEXT("js-spec"))) continue;
        FSourceGroup G;
        for (auto J:Nodes[I].Children) if (Nodes[J].Tag==TEXT("dt")) G.Name=Text(Nodes,J);
        TArray<int32> Pending=Nodes[I].Children; int32 Control=INDEX_NONE;
        while (!Pending.IsEmpty())
        {
            const auto J=Pending.Pop();Pending.Append(Nodes[J].Children);
            if (Nodes[J].Has(TEXT("js-specHandler"))) G.Options.Insert({Nodes[J].Attr.FindRef(TEXT("data-spec-item-id")),ChildText(Nodes,J,TEXT("js-specItemName"))},0);
            if (Nodes[J].Attr.FindRef(TEXT("data-spec-type"))==TEXT("featured") && Nodes[J].Attr.Contains(TEXT("data-rank-ids"))) Control=J;
        }
        if (Control!=INDEX_NONE)
        {
            const auto &C=Nodes[Control];G.RankGroup=C.Attr.FindRef(TEXT("data-featured-spec-rank-group-id"));G.Type=C.Attr.FindRef(TEXT("data-featured-spec-type-id"));
            if ((G.Type!=TEXT("1") && G.Type!=TEXT("2")) || !Match(G.RankGroup,TEXT("^[1-9][0-9]*$"))) return false;
            const auto Target=TEXT("featured-spec-rank-group-")+G.RankGroup; int32 SelectorCount=0,Modal=INDEX_NONE;
            for (int32 J=1;J<Nodes.Num();++J)
            {
                if (Nodes[J].Has(TEXT("js-specSelector")) && Nodes[J].Attr.FindRef(TEXT("data-target"))==Target && Nodes[J].Children.Contains(Control)) ++SelectorCount;
                if (Nodes[J].Attr.FindRef(TEXT("id"))==Target) { if(Modal!=INDEX_NONE)return false;Modal=J; }
            }
            if (SelectorCount!=1 || Modal==INDEX_NONE) return false;
            TArray<FString> Allowed;C.Attr.FindRef(TEXT("data-rank-ids")).ParseIntoArray(Allowed,TEXT(","),false);
            if(Allowed.IsEmpty()||Allowed.Num()>100)return false;
            TSet<FString> Seen;
            for(auto Id:Allowed)if(!Match(Id,TEXT("^[1-9][0-9]*$"))||Seen.Contains(Id))return false;else Seen.Add(Id);
            // The modal can also contain fabric-type filters with their own select_name nodes.
            // Only rank-list entries are listed by data-rank-ids, as in the web parser.
            Pending=Nodes[Modal].Children;
            TArray<int32> RankLists;
            while(!Pending.IsEmpty())
            {
                const auto J=Pending.Pop(); Pending.Append(Nodes[J].Children);
                if(Nodes[J].Has(TEXT("js-featuredSpecRankList"))) RankLists.Add(J);
            }
            if(RankLists.Num()!=1)return false;
            Pending=Nodes[RankLists[0]].Children;
            while(!Pending.IsEmpty())
            {
                const auto J=Pending.Pop();Pending.Append(Nodes[J].Children);
                if(!Nodes[J].Has(TEXT("select_name")))continue;
                const auto Id=Nodes[J].Attr.FindRef(TEXT("data-id"));if(Id==TEXT("0"))continue;
                const auto Name=Text(Nodes,J);
                if(!Allowed.Contains(Id)||Name.IsEmpty()||G.Options.ContainsByPredicate([&](auto V){return V.Id==Id||V.Name==Name;}))return false;
                G.Options.Add({Id,Name});
            }
            if(G.Options.Num()!=Allowed.Num())return false;
        }
        Groups.Add(G);
    }
    const bool Fabric=Groups.Num()==1 && Groups[0].Type==TEXT("1");
    bool All=true, HasPrimary=false, HasRange=false;
    for(const auto &G:Groups) { All &= !G.Options.IsEmpty(); HasPrimary |= G.Name==TEXT("張地") || G.Name==TEXT("カラー") || G.Name==TEXT("ウッド") || G.Name==TEXT("本体カラー"); }
    for(const auto &Dimension:Dimensions) HasRange |= Dimension.Value == 0;
    // Keep existing appearance-only choices unless a range needs per-photo dimensions.
    Handled=Fabric || (Groups.Num()>1 && All && (!HasPrimary || HasRange));
    if(!Handled)return true;
    TArray<FProductImage> Photos;TSet<FString> Urls;
    for(const auto &N:Nodes)
    {
        const auto Url=N.Attr.FindRef(TEXT("src"));
        if(N.Tag!=TEXT("img")||!N.Attr.Contains(TEXT("data-caption"))||Urls.Contains(Url)||!Url.Contains(TEXT("-")+P.ProductId+TEXT("/"))||Url.Contains(TEXT(".."))||!Match(Url,TEXT("^https://static2\\.flymee\\.jp/product_images/[A-Za-z0-9_./-]+$")))continue;
        if(Photos.Num()>=128)return false;Urls.Add(Url);Photos.Add({LabelHash(Url).Left(32),Url,N.Attr.FindRef(TEXT("data-caption"))});
    }
    P.Variants.Reset();
    auto SetSize=[&](FProductVariant &V,const FString &Caption)
    {
        V.WidthMm=Dimensions.FindRef(TEXT("幅"));V.DepthMm=Dimensions.FindRef(TEXT("奥行"));V.HeightMm=Dimensions.FindRef(TEXT("高さ"));
        FRegexMatcher M(FRegexPattern(TEXT("サイズ：幅([0-9]+(?:\\.[0-9]+)?)\\s*[×x]\\s*奥行([0-9]+(?:\\.[0-9]+)?)cm")),Caption);
        if(M.FindNext()){V.WidthMm=FCString::Atod(*M.GetCaptureGroup(1))*10;V.DepthMm=FCString::Atod(*M.GetCaptureGroup(2))*10;}
        return V.WidthMm>0&&V.DepthMm>0&&V.HeightMm>0&&FMath::Max3(V.WidthMm,V.DepthMm,V.HeightMm)<=30000;
    };
    if(Fabric)
    {
        const auto &G=Groups[0];
        for(const auto &Option:G.Options)
        {
            FProductVariant V;V.Name=Option.Name;V.GroupName=G.Name;V.SourceIdKind=TEXT("featured-rank");V.SourceGroupId=G.RankGroup;V.SourceId=Option.Id;
            V.Id=TEXT("featured-rank:")+G.RankGroup+TEXT(":")+Option.Id;V.ImageNote=TEXT("ランクだけでは張地を特定できません。掲載写真の仕様を選んでください");
            if(!SetSize(V,TEXT("")))return false;P.Variants.Add(V);
        }
        for(const auto &Photo:Photos)
        {
            if(!Photo.Caption.StartsWith(G.Name+TEXT("："))||Photo.Caption.Contains(TEXT("旧仕様"))||Photo.Caption.Contains(TEXT("取扱いを終了")))continue;
            const auto Name=Photo.Caption.Mid(G.Name.Len()+1).TrimStartAndEnd();
            const auto *Rank=G.Options.FindByPredicate([&](const auto &V){return Name.EndsWith(TEXT("（")+V.Name+TEXT("）"));});
            if(!Rank)continue;
            FProductVariant V;V.Name=Name;V.GroupName=G.Name;V.SourceIdKind=TEXT("featured-fabric");V.SourceGroupId=G.RankGroup;V.SourceId=Rank->Id+TEXT(":")+LabelHash(Name);
            V.Id=V.SourceIdKind+TEXT(":")+V.SourceGroupId+TEXT(":")+V.SourceId;V.ImageUrl=Photo.Url;
            if(P.Variants.ContainsByPredicate([&](auto X){return X.Id==V.Id;}))continue;
            if(!SetSize(V,TEXT("")))return false;P.Variants.Add(V);
        }
    }
    else for(const auto &Photo:Photos)
    {
        if(Photo.Caption.Contains(TEXT("旧仕様"))||Photo.Caption.Contains(TEXT("取扱いを終了")))continue;
        FProductVariant V;if(!SetSize(V,Photo.Caption))continue;
        TArray<FString> Fields;Photo.Caption.ParseIntoArray(Fields,TEXT("、"),false);for(auto &Field:Fields)Field.TrimStartAndEndInline();
        TArray<FString> GroupIds,Ids,Names;bool Valid=true;
        for(int32 K=0;K<Groups.Num();++K)
        {
            const auto &G=Groups[K];TArray<FSourceOption> Matches;
            for(const auto &Option:G.Options)
            {
                bool Fits=Fields.Contains(G.Name+TEXT("：")+Option.Name);
                FRegexMatcher Alias(FRegexPattern(TEXT("^.+ / [A-Z]{1,3} (.+)$")),Option.Name);
                if(Alias.FindNext())Fits |= Fields.Contains(G.Name+TEXT("：")+Alias.GetCaptureGroup(1));
                if(G.Name==TEXT("幅")||G.Name==TEXT("奥行")||G.Name==TEXT("高さ"))
                {
                    FRegexMatcher M(FRegexPattern(TEXT("^([0-9]+(?:\\.[0-9]+)?)(cm|mm)$")),Option.Name);Fits=false;
                    if(M.FindNext())Fits=FCString::Atod(*M.GetCaptureGroup(1))*(M.GetCaptureGroup(2)==TEXT("cm")?10:1)==(G.Name==TEXT("幅")?V.WidthMm:G.Name==TEXT("奥行")?V.DepthMm:V.HeightMm);
                }
                if(Fits)Matches.Add(Option);
            }
            if(Matches.Num()!=1){Valid=false;break;}
            GroupIds.Add(FString::FromInt(K));Ids.Add(G.RankGroup.IsEmpty()?TEXT("spec:")+Matches[0].Id:TEXT("rank:")+G.RankGroup+TEXT(":")+Matches[0].Id);Names.Add(G.Name+TEXT("：")+Matches[0].Name);
        }
        if(!Valid)continue;
        V.SourceIdKind=TEXT("spec-combination");V.SourceGroupId=FString::Join(GroupIds,TEXT("+"));V.SourceId=FString::Join(Ids,TEXT("+"));V.Id=V.SourceIdKind+TEXT(":")+V.SourceGroupId+TEXT(":")+V.SourceId;
        V.Name=FString::Join(Names,TEXT("／"));V.GroupName=TEXT("組合せ仕様");V.ImageUrl=Photo.Url;
        if(!P.Variants.ContainsByPredicate([&](auto X){return X.Id==V.Id;}))P.Variants.Add(V);
    }
    const auto *Default=P.Variants.FindByPredicate([](auto V){return !V.ImageUrl.IsEmpty();});
    if(!Default||P.Variants.Num()>100)return false;
    Dimensions.Add(TEXT("幅"),Default->WidthMm);Dimensions.Add(TEXT("奥行"),Default->DepthMm);Dimensions.Add(TEXT("高さ"),Default->HeightMm);
    return true;
}
